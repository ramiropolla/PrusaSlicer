# CFF External Slicer Integration — Action Plan

**Read this whole file before doing anything.** This is a living document: a fresh
chat session with zero prior context should be able to read only this file and
know exactly what has been decided, what's done, and what to do next. Update the
**Status** and **Session Log** sections as you make progress — do not rely on
conversation memory surviving between sessions.

## Goal

PrusaSlicer needs to hand off slicing of "CFF" objects (dual-extrusion
polymer + continuous-fiber-filament parts) to a separate, external project,
`cff_slicer` (at `/home/ramiro/code/cff_slicer`), and splice the G-code it
returns into PrusaSlicer's output. `cff_slicer` owns the entire slicing
pipeline for these objects (perimeters, CFF fiber paths, infill, transitions,
supports) and emits complete, ready-to-print G-code — PrusaSlicer does not
re-slice or re-generate toolpaths for these objects itself.

Repos:
- PrusaSlicer: `/home/ramiro/code/PrusaSlicer/src` (git root). Source tree is at
  `/home/ramiro/code/PrusaSlicer/src/src/...` (note the nested `src/`).
- cff_slicer: `/home/ramiro/code/cff_slicer`.

## Decisions already made (do not re-litigate without a strong reason)

1. **cff_slicer is the G-code emitter.** Not PrusaSlicer's `GCode.cpp`. PrusaSlicer
   treats a CFF object as an opaque G-code source and only handles bed-level
   concerns (global start/end G-code, between-objects G-code, sequencing).
2. **Whole-object scope.** cff_slicer emits G-code for the *entire* object
   (polymer + CFF), not just CFF-tool segments to be interleaved by PrusaSlicer.
3. **Transport: subprocess + files, NOT embedded Python.** An earlier WIP commit
   (`libslic3r: add PythonScript from FFglitch [WIP]`, hash `fa2e811f7`) built a
   hand-rolled dlopen/libpython CPython-API embedding
   (`PythonScript.hpp/cpp`, `PythonPrusaInterface.hpp/cpp`) to call into
   cff_slicer in-process. **This has been fully reverted** (see Status below).
   Reasoning for the reversal: once the interface collapsed to "hand off a
   whole object, get G-code back" (a single call per object per slice, not a
   hot per-surface loop), a subprocess is simpler and safer than an embedded
   interpreter:
   - No dlopen/libpython ABI-matching fragility.
   - No GIL/thread-safety concerns from `Print::process()`'s per-object
     `tbb::parallel_for` (each object's call is an independent OS process).
   - No interpreter lifecycle hazards (the old code had to work around
     `Print::~Print()` possibly running on a different thread than
     `Py_Initialize()` did, and could never safely call `Py_Finalize()`).
   - PrusaSlicer already has working infrastructure for exactly this pattern:
     `src/libslic3r/GCode/PostProcessor.cpp`'s `run_post_process_scripts()` /
     `run_script()` spawns an external interpreter/script against a file and
     captures stderr, using `boost::process` on POSIX. Model the new subprocess
     call on this function rather than inventing new process-spawn code.
4. **Data interchange format: 3MF.** PrusaSlicer writes a 3MF bundle (mesh +
   config) using its own existing writer
   (`Slic3r::store_3mf(const char* path, Model* model, const DynamicPrintConfig* config, ...)`,
   declared in `src/libslic3r/Format/3mf.hpp`) and hands the file path to
   cff_slicer via subprocess argv. cff_slicer returns a G-code file path (or
   writes to a path PrusaSlicer specifies).
   - cff_slicer already has real, working 3MF *ingestion* pieces (see
     `cff_slicer/importers/three_mf.py`): `load_3mf_project()` parses build-item
     transforms, unit, and the embedded PrusaSlicer global config
     (`; key = value` lines — the same format PrusaSlicer's 3MF writer emits),
     and `apply_imported_settings()` maps ~30 core keys (layer height,
     perimeters, infill, speeds, temps, bed shape, nozzle diameters,
     start/end/toolchange gcode, and the `cff_*` keys) onto cff_slicer's own
     config schema. Mesh geometry loads via `trimesh.load(bytes, file_type="3mf",
     force="mesh")` (already used in `cff_slicer/ui/pages/part_placement.py`).
   - **Gap**: none of this is wired into `cff_slicer/cli.py` (the only headless
     entry point) yet — it's currently only used from the interactive
     Streamlit page. This is new (but small) work — see Phase 1.
5. **PoC scope constraint: exactly one object on the plate.** This lets
   PrusaSlicer reuse its existing whole-project 3MF writer completely
   unmodified (no need to build a "just this one object" subset exporter
   yet), and avoids the harder problem of interleaving CFF-object G-code with
   natively-generated objects on a shared bed. Multi-object plates are
   explicitly deferred (Phase 4).
   - **Revised 2026-07-07**: dropped the earlier "...and it must be
     CFF-enabled" half of this constraint, per explicit user request — do
     not detect/gate on `cff_infill` at all. **Every** object/plate is
     unconditionally routed through the external cff_slicer tool for now,
     regardless of its CFF settings. `PrintObject::has_cff_regions()` (added,
     then removed the same day) is gone; there is currently no native-slicing
     code path left reachable in practice (the `complete_objects == false`
     branch in `GCode.cpp::_do_export` still exists structurally but is
     unreachable because `Print::validate()` now unconditionally requires
     `complete_objects` + a single object). Reconsider only if/when this
     branch needs to support both native and external slicing side by side
     again (e.g. Phase 4's mixed-plate work).
6. **Sequential printing required.** Every plate must have `complete_objects`
   behavior, unconditionally (see the revision note above — this used to be
   conditional on CFF being enabled, no longer is).
7. **Paint annotations (custom_supports/custom_seam/mmu_segmentation) are
   out of scope for this integration.** cff_slicer's 3MF importer already
   parses these but only as report/preview annotations — the user has said
   this will become "a full feature of the cff slicer" as separate, later
   work. Do not attempt to wire these into the support planner as part of
   this plan.
8. **Progress reporting is required** (added by user request, not yet
   designed in detail — see Phase 1.5/2.4 below). PrusaSlicer's existing hook
   is `PrintBase::set_status(int percent, const std::string &message, ...)`
   (`src/libslic3r/PrintBase.hpp`), which already drives the GUI status bar via
   a callback (see usage in `src/slic3r/GUI/Plater.cpp`). cff_slicer's slicing
   core already supports progress: `run_slice()` in
   `cff_slicer/slicing_runner_impl.py` accepts `progress_cb` and `step_cb`
   callables — but `cli.py` currently doesn't pass them through or print
   anything machine-readable. Design (proposed, confirm/adjust in Phase 1):
   - `cli.py` passes `progress_cb`/`step_cb` that print structured lines to
     **stdout** (not stderr, which `run_script()`'s POSIX impl already
     captures for errors), e.g.:
     ```
     PROGRESS 42.5
     STEP Slicing layer 128/340
     ```
     one line per update, flushed immediately (`flush=True`).
   - PrusaSlicer's subprocess wrapper reads stdout asynchronously line-by-line
     while the child runs (same `boost::process::ipstream` + polling-loop
     pattern `run_script()` already uses for stderr, just a second pipe), parses
     the two line prefixes, and calls `print->set_status(percent, message)` on
     each update.
   - This needs verification/design refinement in Phase 1 (exact cadence,
     whether cff_slicer's existing progress_cb granularity is fine enough to
     be useful, whether to also stream partial G-code — no, don't, just
     progress text).

## Current status

- **Branch**: `2026-06-29_WIP-main-custom-3mf`.
- The old `libslic3r: add PythonScript from FFglitch [WIP]` commit has been
  **fully reverted**. `PythonScript.hpp/cpp`, `PythonPrusaInterface.hpp/cpp`,
  the `LayerRegion.cpp` per-surface hook, the `cff_python_script`/
  `cff_python_venv` config options, and the CMakeLists entries are all gone.
  Confirm this is still true at the start of a session with:
  `git log --oneline -10` and `git status`.
- **Phases 1, 2, and most of Phase 3 are done** (see Session Log and each
  phase's checklist for details and verification). The PrusaSlicer build
  (`/home/ramiro/code/PrusaSlicer/build`, `make -j30 PrusaSlicer`) is clean
  with all of Phase 2's changes in place.
- **No CFF detection**: per explicit user request, PrusaSlicer no longer
  checks whether an object has CFF regions before routing it to cff_slicer —
  every object/plate goes through the external slicer unconditionally (see
  decision 5's revision note). `PrintObject::has_cff_regions()` was added and
  then removed the same day; don't re-add a detection gate without checking
  this decision first.
- **`complete_objects` is forced on, everywhere, always** (default, GUI
  greyed-out, `normalize_fdm()`) — it's no longer possible to hit the "not
  enabled" validate() error. See Phase 2's checklist for the mechanism.
- **`cff_slicer_python_path`/`cff_slicer_repo_path` have real defaults now**,
  resolved from a `~/.cff_slicer` symlink (interim dev convention, not final
  design — see Phase 2's checklist). If `~/.cff_slicer` doesn't exist on
  whatever machine you're running on, recreate it:
  `ln -s /path/to/cff_slicer ~/.cff_slicer` (on this machine it already
  points at `/home/ramiro/code/cff_slicer`).
  **Remaining, and now the user's to run, not mine**: a GUI (not just CLI)
  smoke test, and a deliberate-failure test (Phase 3's second checkbox). Do
  not re-run these unless asked. Phase 4 items remain explicitly deferred,
  not started.

## Phase 1 — cff_slicer: headless 3MF entry point + progress protocol — DONE

Location: `/home/ramiro/code/cff_slicer`.

- [x] Factored 3MF-ingestion logic into a new module
      `cff_slicer/importers/entrypoint.py` (not `three_mf.py` — kept the pure
      parsing/mapping code in `three_mf.py` separate from the mesh/tempfile
      glue). Three functions, in increasing scope:
      - `load_and_merge_3mf_settings(payload, filename, base_cfg) -> (project, cfg, applied, diagnostics)`
        — thin wrapper around `load_3mf_project()` + `apply_imported_settings()`.
      - `load_3mf_mesh_mm(payload, project) -> trimesh.Trimesh` — loads the
        3MF's geometry and scales it to mm per `project.unit`.
      - `import_and_prepare_3mf(payload, filename, base_cfg) -> (mesh_path, cfg)`
        — composes the two above and writes the mesh to a temp STL
        (`tempfile.mkdtemp()`), matching the exact signature this plan
        originally specified. This is what `cli.py` calls.
      All three raise `ThreeMFImportError` on a bad package (unchanged from
      `load_3mf_project`).
- [x] Updated `cff_slicer/ui/pages/part_placement.py`: `_apply_3mf_import_to_settings`
      now calls `load_and_merge_3mf_settings()` instead of calling
      `load_3mf_project()` + `apply_imported_settings()` directly, so the
      settings-merge step can't drift from the CLI's version. Deliberately did
      **not** touch `_prepare_posed_mesh_for_slice()`'s mesh loading — it
      still uses its own generic `trimesh.load()` + `_apply_uploaded_geometry_scale()`
      path shared across stl/ply/3mf uploads, layered with interactive
      placement (rotate/translate/scale sliders) that has no CLI equivalent.
      Forcing that through `import_and_prepare_3mf()` would mean writing an
      STL to a temp dir just to immediately reload it, for no real benefit —
      the part that actually needed to stop being duplicated (the unit-scale
      formula) was already centralized in `three_mf_geometry_scale_mm()`
      before this change.
- [x] Extended `cff_slicer/cli.py`:
      - Accepts `.3mf` as an alternative to the raw `mesh` positional arg
        (detected by suffix); calls `import_and_prepare_3mf()`, which returns
        a swapped-in mesh path and a config dict merged with the 3MF's
        embedded settings, then proceeds into the existing
        `run_slice()`/`export_prusa_gcode()` calls unchanged.
      - `ThreeMFImportError` is caught around the import call and turned into
        a clear stderr message + `SystemExit(1)` (not a raw traceback).
      - `progress_cb`/`step_cb` wired into `run_slice()`, printing
        `PROGRESS <float>` / `STEP <text>` to stdout with `flush=True`. Grepped
        the rest of the slicing/export code path for stray `print()` calls
        that could collide with these prefixes — the only other prints found
        are `[hole-aware] ...`-prefixed, no collision.
- [x] Confirmed still true: no `pyproject.toml`/`setup.py`/`setup.cfg` anywhere
      in the repo. Must still be invoked as `python -m cff_slicer.cli` with
      the cff_slicer repo root as cwd/on `PYTHONPATH`. Carries over unchanged
      to Phase 2's config design (needs both the venv python path and the
      repo root).
- [x] Manually tested in a throwaway venv (`.venv_test/`, `pip install -r
      requirements.txt`, deleted after testing — not committed) using
      `tests/orionam/stl/cube_with_modifer.3mf` from the PrusaSlicer repo's
      scratch files:
      `python -m cff_slicer.cli cube_with_modifer.3mf --gcode /tmp/out.gcode`
      — ran to completion, printed a full stream of `STEP ...`/`PROGRESS
      NN.N` lines ending in `PROGRESS 100.0` / `STEP Completed`, and produced
      27245 lines of well-formed Prusa-flavor G-code (sane header, skirt,
      infill, footer — no placeholder/blank sections). Also smoke-tested the
      3MF-parsing path (before switching to the smaller file) against a real
      production 3MF from `cff_slicer/data/`, which correctly streamed
      `STEP Step 1/5 Mesh` through `Step 3/5 Layer planning` before being
      killed for being too slow/large for a quick smoke test — confirms the
      3MF ingestion + STEP protocol works on non-trivial real input too, not
      just the tiny test cube.
      Ran the existing `tests/test_3mf_import_readiness.py` /
      `test_3mf_paint_preview.py` suites before and after the change (via
      `git stash`): same 4 pre-existing failures both times (missing fixture
      `data/sample_parts/CFF-Test-TwoLines.3mf`, unrelated to this change) —
      confirmed no regressions.

## Phase 2 — PrusaSlicer: subprocess call + G-code splice + progress wiring — DONE

Location: `/home/ramiro/code/PrusaSlicer/src/src/libslic3r` (and
`src/slic3r/GUI/Tab.cpp` for UI options).

- [x] Added config options, both members of the top-level `PrintConfig`
      struct (not per-region — these are plate/machine-integration settings),
      category "CFF", mode `comExpert`:
      - `cff_slicer_python_path` (coString) — path to the venv's `python`.
      - `cff_slicer_repo_path` (coString) — path to the cff_slicer repo root.
      Registered in `PrintConfig.cpp` right after the existing CFF block,
      declared in `PrintConfig.hpp`'s `PrintConfig` (not `PrintRegionConfig`)
      class. Added a UI line (new "External CFF slicer" optgroup) on the
      existing CFF page in `Tab.cpp`, and added both keys to
      `Preset.cpp`'s `s_Preset_print_options` (the "print" preset key list —
      other CFF keys were already there, so these needed to join them to be
      saved/loaded with print presets). Did **not** add them to
      `GUI_Factories.cpp`'s `FREQ_SETTINGS_BUNDLE_FFF` (the "frequently
      changed settings" quick-access list) — expert-only paths, not something
      you toggle per print. Verified with `--help-fff` on the built CLI: both
      options show up as `--cff-slicer-python-path`/`--cff-slicer-repo-path`.
- [x] **2026-07-07 follow-up, per explicit user request**: gave both options
      real defaults instead of `""`, so the feature works out of the box
      without per-machine configuration (still `comExpert`, still
      overridable). Convention: a fixed, known path — `~/.cff_slicer` — that
      is expected to be a **symlink** to wherever the actual cff_slicer
      checkout (with its `.venv/`) lives; "we will control how the venv is
      done anyway" per the user, i.e. deployment/setup is responsible for
      creating/maintaining that symlink, not this code. Created it on this
      machine: `~/.cff_slicer -> /home/ramiro/code/cff_slicer`. Defaults now
      resolve to `~/.cff_slicer` (`cff_slicer_repo_path`) and
      `~/.cff_slicer/.venv/bin/python` (`cff_slicer_python_path`), computed
      at `PrintConfigDef` construction time via a new
      `cff_slicer_default_home_path()` helper in `PrintConfig.cpp` using
      `boost::nowide::getenv("HOME")` (falling back to `USERPROFILE`).
      **Important gotcha found**: this can *not* be done via
      `Slic3r::data_dir()` (PrusaSlicer's own per-user config dir, which
      would have been the more idiomatic choice) — `data_dir()` is backed by
      a plain global `g_data_dir` string that's only populated by
      `set_data_dir()` inside `main()`, whereas `print_config_def` is a
      namespace-scope `const` global constructed during static
      initialization, *before* `main()` runs. Using `data_dir()` here would
      have silently baked in an empty string. Raw `getenv()` doesn't have
      this problem since env vars are available from process start. This is
      explicitly called out as **interim**: "in the final product this
      should be ... a known path" — e.g. bundled/resolved relative to the
      installed PrusaSlicer executable — the symlink convention is a
      development-time stand-in, not the final design.
      Verified: sliced `box.stl` with CFF settings via CLI passing *no*
      `--cff-slicer-*` flags at all — resolved the defaults and completed
      successfully.
- [x] **2026-07-07 follow-up, per explicit user request**: `complete_objects`
      is now forced on, unconditionally, everywhere, instead of erroring in
      `Print::validate()` when it's off:
      - `PrintConfig.cpp`: default value changed from `false` to `true`.
      - `DynamicPrintConfig::normalize_fdm()` (`PrintConfig.cpp`, called from
        `Print::apply()` via `PrintApply.cpp`) now force-sets
        `complete_objects` to `true` unconditionally if the key is present —
        this is the central choke point for GUI, CLI, and project-load
        config application, so it can't be bypassed by an old
        project/preset/profile that happens to have it saved as `false`.
      - `ConfigManipulation::update_print_fff_config()` (GUI): silently
        force-applies `complete_objects = true` if it's ever seen off, and
        calls `toggle_field("complete_objects", false)` every update to grey
        out the checkbox — same pattern the codebase already uses for
        cross-option enable/disable (e.g. `has_cff_infill` a few lines
        below), just unconditional instead of value-dependent.
      - Kept `Print::validate()`'s explicit check as a defense-in-depth
        safety net (now unreachable in practice) rather than removing it —
        cheap insurance against some future path bypassing normalization.
      Verified via CLI: `--no-complete-objects` no longer errors; the slice
      completes with `complete_objects` silently forced back to `true`.
- [x] ~~Detection~~ **Removed same day, per explicit user request** ("we
      don't need to detect cff regions to select the custom slicer, just
      always use the custom slicer"). Originally added
      `PrintObject::has_cff_regions() const` (`Print.hpp`/`PrintObject.cpp`)
      — true if any of `all_regions()` has `cff_infill.value` set, matching
      the existing precedent in `ConfigManipulation.cpp:310` — but this is
      now deleted entirely (it had exactly two call sites, both replaced by
      unconditional behavior below). If a future phase needs to distinguish
      CFF from native objects again (e.g. Phase 4 mixed plates), this is
      where to re-add that detection; `cff_infill.value` on
      `region.config()` is still there to query.
- [x] Enforced the phase-scope constraint inside `Print::validate()`
      (`Print.cpp`, right after the "empty print" check): **unconditionally**
      (no longer gated on CFF detection) error out if there's more than one
      object on the plate, or if `complete_objects` isn't enabled. Reuses
      `Print::validate()`'s existing `std::string` error-message return
      convention — no new validation plumbing needed.
- [x] New module `src/libslic3r/GCode/CffExternalSlicer.hpp/.cpp`
      (registered in `libslic3r/CMakeLists.txt`), exposing
      `std::string run_cff_external_slicer(Print &print, const PrintObject &object)`.
      Writes a scratch-dir 3MF via `store_3mf()` (passing a *copy* of
      `print.model()`, since `store_3mf()`'s docs say it may repair/modify the
      model it's given — didn't want that mutating the live GUI model),
      spawns `<cff_slicer_python_path> -m cff_slicer.cli <3mf> --gcode <out.gcode>`
      via `boost::process::child` with `process::start_dir(repo_path)` as its
      cwd, using an argv-style call (no shell) since we don't need shell
      features and it sidesteps quoting entirely — simpler than
      `PostProcessor.cpp`'s shell-string approach, which exists there only
      because post-process scripts are arbitrary user-supplied command
      lines.
      - **Deviated from the plan's single-thread polling sketch**: reading
        stdout and stderr sequentially on one thread (as `PostProcessor.cpp`
        does for its one stream) can deadlock two pipes at once — if the
        child fills the OS pipe buffer of the stream you're not currently
        blocked on, both sides stall. Used one thread reading stderr
        (accumulating into a string for error messages) and the calling
        thread reading stdout line-by-line (parsing `PROGRESS`/`STEP` and
        calling `print.set_status()` on each line), then `child.wait()` +
        `stderr_reader.join()`.
      - `process::child`'s constructor itself can throw (e.g. exec failure)
        separately from a non-zero exit code — wrapped construction in
        try/catch, re-thrown as `Slic3r::RuntimeError`.
      - `print` is taken non-const specifically because `set_status()` is a
        non-const method; the call site (`GCode.cpp::_do_export`) already
        has a non-const `Print&` so this required no upstream changes.
      - Scratch 3MF/gcode files are left on disk after the call (same
        "doesn't always clean up" tradeoff `PostProcessor.cpp` makes) —
        useful for debugging a PoC, revisit if it matters later.
- [x] G-code splice: in `GCode.cpp::_do_export`'s sequential
      (`complete_objects`) per-object loop, right at the
      `this->process_layers(...)` call for each object instance — chose
      **not** to store the G-code as a new `PrintObject` member the way the
      plan sketched, because the phase-scope constraint already guarantees
      at most one object per plate, so there's nothing to cache across
      calls; computing it synchronously at the point of use is simpler and
      sufficient for now. **Unconditionally** (no detection — see the
      decision-5 revision note above) calls
      `run_cff_external_slicer(print, object)` and `file.writeln()`s the
      result instead of calling `process_layers()` — still wrapped by the
      loop's surrounding global start/end/between-objects G-code exactly as
      the plan wanted. The `complete_objects == false` branch further down in
      `_do_export` still calls `process_layers()` unconditionally and is now
      unreachable in practice (see decision 5's revision note) — left alone
      rather than deleted, since ripping it out is a bigger structural change
      than this request asked for.
      **Important discovery**: deliberately did *not* try to skip
      `Print::process()`'s native `make_perimeters()`/`infill()`/support
      steps for the externally-sliced object (even though their output is
      thrown away). `GCode.cpp`'s tool-ordering setup
      (`_do_export`, ~line 1163) throws `"No extrusions were generated for
      objects"` if `ToolOrdering` finds no extruder usage across the whole
      print — for an object with trivial/absent native perimeters, that
      throw would fire *before* ever reaching the per-object loop where the
      external G-code gets spliced in. Letting the native pipeline run
      (wastefully, but harmlessly for a small PoC object) keeps `ToolOrdering`
      fed with real per-layer extrusion data derived from the region's own
      config, avoiding this trap. Revisit only if native-pipeline cost on
      large objects becomes a real problem.
      Verified the G-code preview/time-estimator path directly consumes
      spliced-in text: `GCodeOutputStream::write()` feeds every write
      (including our one big `writeln()` call) through
      `m_processor.process_buffer()` inline, the same as any other
      multi-line G-code block already written through this path (e.g. custom
      start G-code) — no special-casing needed.
- [x] Error handling, end to end, all raising `Slic3r::RuntimeError` with a
      clear, translated (`_u8L`) message: missing python/repo path config;
      configured paths that don't exist; subprocess launch failure (through
      the try/catch above); non-zero exit code (message includes captured
      stderr); missing output G-code file; empty output G-code file.

## Phase 3 — End-to-end smoke test — DONE (CLI only; GUI not yet verified)

Done via the headless CLI (`prusa-slicer -g ...`), not the GUI — see the CLI
note below.

- [x] `tests/orionam/stl/cube_with_modifer.3mf` and `benchy.3mf` turned out to
      have CFF *disabled* (`cff_infill = 0`) in their embedded config, so
      instead used `resources/shapes/box.stl` (a plain built-in test shape)
      with CFF enabled entirely via CLI flags — no need for a dedicated CFF
      test 3MF for this smoke test.
- [x] Sliced through the full new pipeline via
      `./src/prusa-slicer -g --complete-objects --cff-infill --fill-density 20%
      --perimeters 2 --cff-perimeters 1 --cff-extruder 2 --nozzle-diameter 0.4,0.4
      --extruder-colour "#FF0000,#00FF00" --temperature 200,200
      --first-layer-temperature 200,200 --cff-slicer-python-path
      .../cff_slicer/.venv/bin/python --cff-slicer-repo-path .../cff_slicer
      -o out.gcode resources/shapes/box.stl`:
      - Confirmed progress updates: the CLI's default status callback
        (`printf("%d => %s\n", ...)` in `PrintBase.hpp`) printed a live stream
        of `NN => CFF slicer: Step X/5 ...` lines through to `100 => CFF
        slicer: done`, sourced from cff_slicer's stdout `PROGRESS`/`STEP`
        protocol exactly as designed.
      - Confirmed the resulting G-code is well-formed: PrusaSlicer's own
        start G-code (temperature, homing) first, then the spliced-in
        `; Generated by CFF slicer (Prusa flavor)` body, then PrusaSlicer's
        own end G-code and config-dump footer. ~39k lines, no
        placeholder/blank sections.
      - First attempt (no explicit printer profile, so only 1 configured
        extruder) produced a flood of `GCodeProcessor encountered an invalid
        toolchange (T1)` warnings from the time-estimator, because
        cff_slicer's G-code references a 2nd tool that didn't exist in the
        ad hoc single-extruder config — not a bug in the splice, just a
        mismatch between the smoke test's minimal config and cff_slicer's
        dual-extrusion output. Confirmed clean (zero warnings) once
        `--nozzle-diameter 0.4,0.4` (2 extruders) was supplied. **Real
        printer profiles used with this feature must be genuinely
        dual-extruder.**
      - Did **not** verify the GUI progress bar / G-code preview visually
        (no GUI smoke test performed this session, only headless CLI) — the
        underlying mechanism (`set_status()` → the same callback the GUI
        progress dialog already listens to) is unchanged from every other
        print step, so this is a low-risk gap, but still worth eyeballing.
- [ ] Confirm behavior when cff_slicer fails (e.g. deliberately break the
      input) — the error should surface clearly in PrusaSlicer's UI, not hang
      or crash. **Not yet tested.**

**2026-07-07: user is running the remaining two items above themselves** (GUI
smoke test + deliberate-failure test) — do not re-run these unless asked.

## Phase 4 — Deferred / explicitly out of scope for now

Do not start these unless the user asks — listed here so a future session
knows they were considered and intentionally deferred, not forgotten:

- Multi-object and mixed CFF/native-object plates (needs either a real
  per-object 3MF subset exporter, or per-layer interleaving of cff_slicer's
  output with natively-generated layers).
- Feeding paint annotations (custom_supports/custom_seam/mmu_segmentation)
  into cff_slicer's support planner — tracked as the user's own separate
  "full feature" work on the cff_slicer side.
- Any move toward cff_slicer's own planned FastAPI job-queue architecture
  (`docs/planning/transition2fastapi.md` in the cff_slicer repo) — only
  reconsider if per-call process-startup overhead or the polling-based
  progress protocol actually becomes a real problem in practice.

## Session Log

Keep this in reverse-chronological order (newest entry at top). Each entry:
date, what was done/decided, what's blocked or open, what the next concrete
step is. Keep entries terse — this is a changelog, not a narrative.

- **2026-07-07 (yet later)** — Third round of follow-ups from user feedback
  (the user hit a real "complete objects not selected" validate() error while
  running their own smoke test): forced `complete_objects` on everywhere
  (default value, `normalize_fdm()`, and a greyed-out GUI checkbox via
  `ConfigManipulation`) instead of erroring; gave `cff_slicer_python_path`/
  `cff_slicer_repo_path` real defaults pointing at a new `~/.cff_slicer`
  symlink (→ `/home/ramiro/code/cff_slicer`) instead of requiring manual
  per-machine config, explicitly flagged as an interim convention until the
  "final product" resolves cff_slicer's location some other way. Full
  `make -j30 PrusaSlicer` build clean; verified via CLI that a CFF slice now
  works with *zero* `--cff-slicer-*`/`--complete-objects` flags passed. See
  Phase 2's checklist for the full details of each change. **Next step**:
  same as before — user is running the GUI smoke test and deliberate-failure
  test themselves.

- **2026-07-07 (even later)** — Two follow-ups from user feedback, no new
  testing needed (user is running the smoke tests themselves from here):
  1. Amended cff_slicer's Phase 1 commit to add a `Co-Authored-By: Claude`
     trailer (now `eaedc9e`, was `68cfc11`) per explicit user request; saved
     a standing feedback memory to always include this trailer on commits in
     both repos going forward.
  2. Removed CFF-region detection entirely, per explicit user request ("just
     always use the custom slicer") — see decision 5's revision note above
     for the full reasoning. Deleted `PrintObject::has_cff_regions()`;
     `Print::validate()`'s single-object/`complete_objects` guard and
     `GCode.cpp`'s G-code splice are now unconditional (every object goes
     through cff_slicer, not just CFF-enabled ones). `make -j30 PrusaSlicer`
     confirmed clean after the removal.
  **Next step**: unchanged from the entry below — GUI smoke test and
  deliberate-failure test, now the user's to run.

- **2026-07-07 (later)** — Completed Phase 2 entirely, in the PrusaSlicer
  repo (uncommitted as of this writing on branch
  `2026-06-29_WIP-main-custom-3mf` — not asked to commit yet). Added
  `cff_slicer_python_path`/`cff_slicer_repo_path` config options,
  `PrintObject::has_cff_regions()`, a `Print::validate()` guard for the
  single-object/complete_objects constraint, the new
  `GCode/CffExternalSlicer.hpp/.cpp` subprocess module, and the G-code splice
  in `GCode.cpp::_do_export`'s per-object loop. Full `make -j30 PrusaSlicer`
  build is clean. Ran Phase 3's smoke test via the headless CLI (not the
  GUI): a CFF-enabled `box.stl` slice produced valid, complete G-code with a
  live `PROGRESS`/`STEP` stream from cff_slicer showing up through
  `set_status()`. One real gotcha found: the ad hoc single-extruder test
  config produced `GCodeProcessor` "invalid toolchange" warnings because
  cff_slicer's G-code assumes 2 configured extruders — resolved by using
  `--nozzle-diameter 0.4,0.4`; **not a bug, just a reminder that this feature
  needs a genuinely dual-extruder printer profile.**
  **Next step**: a GUI smoke test (progress bar, G-code preview) and the
  deliberate-failure test — both still open in Phase 3's checklist. After
  that, Phase 2/3 are fully done and only Phase 4 (explicitly deferred)
  remains.

- **2026-07-07** — Completed Phase 1 entirely, in the `cff_slicer` repo
  (committed: `68cfc11 feat(cli): headless 3MF ingestion with progress
  protocol`, on branch `branch/stability-3mf-input`). Added
  `cff_slicer/importers/entrypoint.py` (`load_and_merge_3mf_settings`,
  `load_3mf_mesh_mm`, `import_and_prepare_3mf`); updated
  `cff_slicer/ui/pages/part_placement.py` to reuse the settings-merge piece;
  extended `cff_slicer/cli.py` to accept `.3mf` input and stream
  `PROGRESS`/`STEP` lines. Verified end-to-end in a scratch venv (deleted
  after use) with both a tiny test cube (full run to valid G-code) and a real
  production 3MF (partial run, confirmed the STEP stream on non-trivial
  input). No regressions in the existing 3MF-import test suite (same 4
  pre-existing failures from a missing fixture, confirmed via `git stash`).
  **Next step**: Phase 2 — the PrusaSlicer C++ side (config options,
  subprocess spawn modeled on `PostProcessor.cpp`, G-code splice). Nothing
  started there yet.

- **(plan created)** — Wrote this plan from scratch after the user reverted
  the embedded-Python WIP commit and started branch
  `2026-06-29_WIP-main-custom-3mf`. Confirmed via code inspection: cff_slicer's
  3MF importer (`three_mf.py`) and settings mapper
  (`apply_imported_settings`) are real and working but only wired into the
  Streamlit UI, not `cli.py`; cff_slicer has no `pyproject.toml`/`setup.py`;
  PrusaSlicer already has `store_3mf()` (`Format/3mf.hpp`) and a working
  subprocess-execution pattern in `PostProcessor.cpp::run_script()` to model
  the new code on; PrusaSlicer already has `PrintBase::set_status()` as the
  progress-reporting hook into the GUI. Nothing implemented yet — Phase 1 is
  the next concrete step.
