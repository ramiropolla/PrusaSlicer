# CFF Orion Tab Integration — Action Plan

**Read this whole file before doing anything.** This is a living document, same
convention as `CFF_EXTERNAL_SLICER_PLAN.md` in this same directory: a fresh chat
session with zero prior context should be able to read only this file and know
exactly what has been decided, what's done, and what to do next. Update the
**Current status** and **Session Log** sections as you make progress — do not
rely on conversation memory surviving between sessions.

## Relationship to CFF_EXTERNAL_SLICER_PLAN.md

Read that file first if you haven't — it covers Phases 1-3 of the overall CFF
integration (headless 3MF ingestion in cff_slicer, the PrusaSlicer subprocess
call + G-code splice, the Orion webview tab itself). **All of that is DONE**
and working: PrusaSlicer already hands a whole object off to
`cff_slicer.cli` via subprocess + 3MF, splices the returned G-code into its
own output, and shows live progress via `PROGRESS`/`STEP` stdout lines. This
plan is the next layer of work: making the Orion *tab* (the wxWebView pointed
at cff_slicer's Streamlit app) show the right subset of that app's UI, and
closing the cancellation gap in the existing subprocess call. Do not re-open
or redesign anything from the other plan's Phases 1-3 as part of this one.

## Goal — the concrete user flow this plan must produce

1. Open PrusaSlicer. Add an object, scale/move it, paint supports/seam as
   usual — 100% native PrusaSlicer, nothing from cff_slicer involved.
2. Click the Orion tab. See **only** cff_slicer settings that have no
   PrusaSlicer equivalent (CFF-only process/motion/infill parameters, layer
   heater, etc.) — no mesh upload, no placement UI, no duplicated
   print/filament/printer settings that PrusaSlicer already owns.
3. Go back to the plater, click "Slice Now". This already hands off to
   cff_slicer and works. If the user hits Cancel while cff_slicer is
   running, the external `cff_slicer` process must actually be killed, and
   PrusaSlicer must show its normal graceful-cancel state, not an error
   dialog.
4. See the resulting G-code in PrusaSlicer's own G-code preview, as already
   happens today.
5. Optionally click back into the Orion tab and see cff_slicer's own 2D/3D
   slicing diagnostics view for that same run (CFF-specific overlays Prusa's
   viewer has no concept of — corner-rounding candidates, transition
   markers, fiber anchors, layer-heater temperature stacks, etc.) — this
   should show up as the default/most-recent run with no manual DB-picking.

The same cff_slicer Streamlit app must remain fully usable standalone via a
normal browser with none of these restrictions — everything here is gated by
one flag/query-param inside the single existing app, not a fork or a second
app.

## Background: capability inventory (condensed from the design conversation)

A full-repo research pass over cff_slicer's Streamlit app (`ui/pages/*.py`,
`ui/*.py`, `cli.py`, `slicing_runner_impl.py`, `slice_execution.py`,
`slice_jobs.py`/`slice_worker.py`, `importers/*.py`) produced this
categorization. Do not re-derive this from scratch; re-verify specific files
only if something here looks stale.

**Prusa-only (cff_slicer's own version becomes dead weight once embedded):**
mesh upload/placement/rotate/translate/scale/"center on bed", bed
shape/build-volume config, live 3D mesh preview, paint-annotation preview
(never wired into any page today anyway — leave unwired), the disk-based
session-recovery UX in `part_placement.py` (last upload/placement/job
rehydration on restart), the manual "Export G-code" button (automatic via the
CLI handoff already).

**cff_slicer-only, belongs in the Orion tab (no Prusa equivalent):**
CFF process (perimeter transition planner incl. A*/direct modes and all
tuning, corner rounding, exposed-CFF-near-voids suppression, coverage/
placement), CFF motion (fiber-break jog, anchors, end-of-line squeeze, CFF
G-code injection), CFF infill (pattern, rounding radius, keepout relief,
density-vs-spacing), layer heater (full sub-page: gradients, island-area
response, per-tool assignment), CFF/layer-heater tool assignment, parallel
layer workers, hole-aware clipping, line-type print order, CFF-as-G1/
CFF-emit-E firmware flags.

**Deliberately NOT duplicated even though cff_slicer's UI currently has forms
for them:** filament temps, bed temp, retraction, fan curves, acceleration/
jerk, filament diameter/flow. PrusaSlicer already owns these; they reach
cff_slicer through the existing 3MF-embedded-config import
(`apply_imported_settings`'s ~30-key mapping). A second editable copy would
let the two drift — this is the reason the old `cff_infill`/`cff_perimeters`/
etc. options are being dropped from PrusaSlicer's own `PrintConfig` too (per
explicit user request, separate from this plan but the same underlying
reasoning: the Orion tab, once built out per this plan, is the *complete*
CFF-only options surface; Prusa's old bare handful of `cff_*` options was a
stale, incomplete PoC subset of it).

**Both / worth keeping as an optional second view:** the 2D sliced-view and
3D G-code toolpath viewer (`sliced_view.py`, `gcode_3d.py`) — Prusa's own
preview stays the default, but these draw CFF-specific diagnostics with
nothing to compare against in Prusa's viewer, so keep them reachable from the
Orion tab. Layer-heater temperature 3D view/export similarly has no Prusa
equivalent to fall back to.

## Decisions made in this planning session (do not re-litigate without a strong reason)

1. **Config duplication policy**: in embed mode, cff_slicer's settings UI
   shows *only* settings with no Prusa equivalent (see categorization above).
   Standalone (non-embedded, plain browser) use of the Streamlit app is
   untouched — full functionality, since it must keep working independently
   for direct cff_slicer development/testing outside PrusaSlicer.
2. **Mechanism**: a single flag inside the existing Streamlit app, driven by
   a URL query parameter, defaulting to OFF (full app, today's exact
   behavior) when absent. Proposed param: `?embed=orion` — not locked, finalize
   in Phase 2.
3. **Slicing invocation is unchanged.** Prusa's `run_cff_external_slicer()`
   keeps calling `cli.py` directly, exactly as Phase 2 of the other plan
   built it. cff_slicer's own `slice_jobs.py`/`slice_worker.py`
   background-job-with-abort model is *not* used for Prusa-triggered
   slices and is out of scope for this plan — it remains only behind the
   standalone Streamlit "Slice now" button (which is itself hidden in embed
   mode, see Phase 2's table).
4. **Cancellation is implemented entirely on the PrusaSlicer/C++ side.**
   `run_cff_external_slicer()` gains a watcher that kills the child process
   when `Print::canceled()` becomes true, and reports it to the caller as a
   graceful cancel (`Slic3r::CanceledException`, declared in
   `PrintBase.hpp`), not as a slicing error. No changes needed on
   cff_slicer's Python side — default process-kill behavior (no signal
   handler) is sufficient since `cli.py` is a synchronous, single-shot
   script with nothing that needs graceful shutdown.
5. **Diagnostics-view auto-discovery via a fixed run path, not new discovery
   code.** `run_cff_external_slicer()` will start passing an explicit
   `--db <cff_slicer_repo_path>/output/runs/prusa/slicing.sqlite` (today it
   passes no `--db` at all, so `cli.py` silently defaults to
   `data/out.sqlite` inside the repo, which happens to be found today by
   `visualization_data.discover_run_db_files()`'s flat-`data/*.sqlite`
   fallback — but only by accident, and it collides with cff_slicer's own
   dev use of that same default path). Landing it inside
   `output/runs/prusa/` instead puts it in the exact directory tree
   (`output/runs/*/slicing.sqlite`) the viewers already scan and sort by
   mtime, so it surfaces as the default/most-recent run automatically, no
   changes needed to `discover_run_db_files()` itself. This folder is reused/
   overwritten every Prusa-triggered slice — single-run history only,
   matching the existing single-object-on-plate PoC scope
   (`CFF_EXTERNAL_SLICER_PLAN.md` decision 5). Multi-run history is out of
   scope here.
6. **Scratch 3MF/G-code files are unchanged** — stay in the OS temp scratch
   dir exactly as today. Only the DB path changes, since only the DB needs
   to be discoverable by the Streamlit viewers (Prusa reads the G-code text
   directly, it doesn't need cff_slicer's copy to be discoverable).
7. **PrusaSlicer launches the Streamlit server itself, at PrusaSlicer
   startup (not lazily on first Orion-tab view).** Spawns
   `<cff_slicer_python_path> -m streamlit run streamlit_app.py --server.port
   8080 --server.headless true` (reusing the existing
   `cff_slicer_python_path`/`cff_slicer_repo_path` config options from the
   other plan's Phase 2) as a long-lived child process unconditionally when
   PrusaSlicer's main GUI process starts, and terminates it when PrusaSlicer
   exits. The user should never need to manually start the Streamlit server
   for the Orion tab to work. This is a long-lived process, unlike
   `CffExternalSlicer.cpp`'s one-shot-and-wait subprocess — model ownership
   on it (argv-style spawn, no shell) but the lifecycle management (start at
   app startup, kill at app shutdown, no waiting on it in between) is new
   and belongs in its own small module, not bolted onto
   `CffExternalSlicer.cpp`. See Phase 4.

## Open items — resolve before/at the start of Phase 2

- **Exact query-param name/value and sidebar treatment** (hide entirely vs.
  show a restricted 2-3-item radio) are implementation details for Phase 2;
  the table there proposes defaults but isn't locked.

## Current status

Nothing in this plan is implemented yet. `CFF_EXTERNAL_SLICER_PLAN.md`'s
Phases 1-3 (the subprocess call, G-code splice, and Orion tab's existence as
a bare webview) are done and are the foundation this plan builds on.

## Phase 1 — PrusaSlicer: cancel support for the external slice

Location: `src/libslic3r/GCode/CffExternalSlicer.cpp`/`.hpp`. No changes
needed in `GCode.cpp` (the call site's existing `print.throw_if_canceled()`
calls before/after the loop iteration stay as-is — they're just too coarse
on their own, since they only fire between objects, never *during* one).

- [ ] In `run_cff_external_slicer()`, add a watcher that polls
      `print.canceled()` at a short interval (e.g. every 150-250ms) while
      the child subprocess is alive, and calls `child->terminate()`
      (`boost::process::child`) as soon as cancellation is requested. This
      can be a third thread, or folded into the existing `stderr_reader`
      thread's loop — either is fine, just make sure it doesn't race with
      the main thread's `std::getline(out_stream, ...)` loop or
      `child->wait()`.
  - Note: confirm `boost::process::child::terminate()`'s exact semantics
    during implementation (expected: sends `SIGKILL` on POSIX — abrupt, but
    fine here since `cli.py` has no cleanup that needs a graceful `SIGTERM`
    first).
- [ ] After `child->wait()` (and joining the reader thread(s)), check
      `print.canceled()` **before** interpreting `exit_code`: if canceled,
      throw `Slic3r::CanceledException` (from `PrintBase.hpp`, already
      transitively included via `Print.hpp`) instead of falling into the
      current non-zero-exit-code -> `Slic3r::RuntimeError` path. Killing the
      child will itself produce a non-zero/signaled exit code, which must
      not be reported as a slicer failure.
- [ ] Manual test (needs the GUI — the CLI smoke test path in the other plan
      can't exercise interactive cancel): start slicing a CFF object, hit
      Cancel partway through. Confirm: (a) the `cff_slicer` Python process
      actually disappears from `ps`/Task Manager promptly, not left running
      to completion in the background; (b) PrusaSlicer shows its normal
      "canceled" state, not an error dialog; (c) slicing can be started
      again afterward cleanly, no leftover state/lock issues.

## Phase 2 — cff_slicer: embed-mode flag + page/section hiding

Location: `cff_slicer/ui/navigation.py` and each `ui/pages/*.py` file.

### Mechanism

- [ ] Read a query param (proposed `st.query_params.get("embed")`) once in
      `render_app()`. Any truthy value (e.g. `embed=orion`) = embed mode ON;
      absent = full standalone app, must be byte-for-byte today's behavior.
- [ ] In embed mode, restrict the sidebar `PAGES` dict to only
      `{"Print Settings": ..., "Sliced view (2D)": ..., "G-code 3D": ...}`
      (Part placement, Filament Settings, Printer Settings dropped from
      navigation — see table below). Decide whether to keep a 3-item radio
      or hide the sidebar nav entirely and drive page selection purely via
      the existing `?page=<slug>` query param (already supported by
      `navigation.py` today) combined with `?embed=orion`.
- [ ] Thread the embed flag down into `print_settings_sections.py` and its
      section modules so each section renders only its CFF-only subset when
      embedded — this is the bulk of the real work, see the table below.
- [ ] Optional, do last if time allows: hide Streamlit's own chrome
      (top-right menu, "Deploy" button, footer, running-man spinner) when
      embedded, via injected CSS or `.streamlit/config.toml`'s `[client]
      toolbarMode`. Not required for the core flow to work.

### Page/section disposition in embed mode

| Page / section | Embed mode | Why |
|---|---|---|
| Part placement | **Hidden entirely** | superseded by Prusa's plater + Prusa-triggered subprocess call |
| Print Settings > Layers/perimeters/extrusion width/skirt/supports/speeds (`print_settings_machine_section.py`) | **Hidden** — but re-check the CFF-line-width-from-fiber-diameter control specifically during implementation, it may need to survive | duplicates Prusa's own Print Settings |
| Print Settings > Polymer infill (`print_settings_infill_section.py`) | **Hidden** | duplicates Prusa's own infill settings |
| Print Settings > CFF infill (same file) | **Kept** | no Prusa equivalent |
| Print Settings > CFF process incl. nested CFF motion (`print_settings_cff_process_section.py` + `print_settings_cff_motion_section.py`) | **Kept, all of it** | entirely CFF-only |
| Print Settings > Advanced (`print_settings_advanced_section.py`) | **Kept, all of it** | pipeline-internal knobs, no Prusa equivalent |
| Filament Settings | **Hidden**, except CFF material (tensile/elongation), CFF temperature ramps if genuinely absent from Prusa's filament model, chamber heater (confirm no Prusa equivalent before keeping) | mostly duplicates Prusa filament presets |
| Printer Settings | **Hidden**, except extruder tool-assignment for CFF/layer-heater tools, the entire Layer Heater sub-panel, CFF-as-G1/CFF-emit-E firmware flags | mostly duplicates Prusa printer presets; layer heater + tool assignment have no Prusa concept |
| Sliced view (2D) | **Kept, unchanged** | CFF-specific diagnostics |
| G-code 3D (incl. layer heater temperature sub-view) | **Kept, unchanged** | CFF-specific diagnostics |

- [ ] For Filament/Printer Settings, since only a few fields survive: keep
      them as their own (now much shorter) pages rather than folding the
      survivors into Print Settings — this avoids restructuring the
      underlying save/session-state code, only the rendered widgets change
      per the embed flag.

## Phase 3 — run-output discoverability for the embedded diagnostics viewers

Location: PrusaSlicer's `CffExternalSlicer.cpp` only — no cff_slicer changes
needed (`discover_run_db_files()` is used as-is, see decision 5 above).

- [ ] Change the `cli.py` invocation to add an explicit
      `--db <repo_path>/output/runs/prusa/slicing.sqlite`, creating the
      `output/runs/prusa/` directory first via `fs::create_directories`
      (same pattern already used for the scratch dir elsewhere in this
      file).
- [ ] Leave the `--gcode` argument pointing at the existing OS-temp scratch
      dir, unchanged.
- [ ] Manual test: run a Prusa-triggered slice, then open cff_slicer's
      Sliced view (2D) / G-code 3D pages (plain browser is fine for this
      test, embed mode not required) and confirm the run shows up as the
      default/most-recent entry with no manual DB-path entry needed.

## Phase 4 — PrusaSlicer: launch the Streamlit server at startup + point the Orion tab at embed mode

Location: new small module (e.g.
`src/slic3r/GUI/CffStreamlitServer.hpp`/`.cpp`, or similar — naming not
locked) for the server lifecycle, plus `src/slic3r/GUI/WebViewPanel.cpp`
(`OrionWebViewPanel`) for the URL change, plus wherever PrusaSlicer's GUI
app-startup/shutdown sequence lives (`GUI_App.cpp` — confirm the exact
startup/shutdown hook to use when implementing).

- [ ] New module: on PrusaSlicer GUI startup, spawn
      `<cff_slicer_python_path> -m streamlit run streamlit_app.py
      --server.port 8080 --server.headless true` with
      `process::start_dir(cff_slicer_repo_path)`, argv-style (no shell),
      following the same config-validation error handling
      `CffExternalSlicer.cpp` already has (missing python/repo path,
      configured paths that don't exist, launch failure) but reported at
      startup rather than at slice time. Unlike `CffExternalSlicer.cpp`,
      do **not** wait/block on this child — store the `boost::process::child`
      handle and return immediately; the server keeps running in the
      background for the whole PrusaSlicer session.
- [ ] On PrusaSlicer exit, terminate that child process cleanly (prefer a
      graceful stop if Streamlit responds to `SIGTERM` sensibly — confirm
      during implementation — falling back to `terminate()` if not).
- [ ] Decide + handle the "port already in use" case (e.g. a previous
      PrusaSlicer instance's server still shutting down, or the user already
      has one running manually) — at minimum, don't crash PrusaSlicer
      startup over it; a logged warning and continuing (the Orion tab will
      just show a connection error) is an acceptable first pass.
- [ ] Change `OrionWebViewPanel`'s hardcoded URL from `http://localhost:8080`
      to include the embed query param Phase 2 lands on (e.g.
      `http://localhost:8080/?embed=orion`).
- [ ] Full end-to-end manual test of the goal's exact flow: open
      PrusaSlicer, add + modify an object natively (scale/move/paint), open
      the Orion tab and confirm only CFF-only settings + diagnostics pages
      are visible (no mesh upload, no placement, no duplicated settings),
      return to the plater, click Slice Now, confirm Cancel works cleanly
      mid-slice, confirm Prusa's own G-code preview shows the result on
      success, then reopen the Orion tab and confirm the Sliced
      view/G-code 3D pages default to that same run's diagnostics with no
      manual picking.

## Session Log

Keep this in reverse-chronological order (newest entry at top). Each entry:
date, what was done/decided, what's blocked or open, what the next concrete
step is.

- **2026-07-07 (later)** — Resolved the plan's one open item per explicit
  user request: PrusaSlicer launches the Streamlit server itself,
  unconditionally at PrusaSlicer startup (not lazily on first Orion-tab
  view), and terminates it on exit — this is now decision 7 and Phase 4's
  checklist, not an open question. No code written yet.

- **2026-07-07 (plan created)** — Wrote this plan after: (a) a research-agent
  pass inventorying every file in cff_slicer's Streamlit app
  (`ui/pages/*.py`, `ui/*.py`, `cli.py`, `slicing_runner_impl.py`,
  `slice_execution.py`, `slice_jobs.py`/`slice_worker.py`,
  `importers/*.py`) and categorizing each capability as Prusa-only/
  cff_slicer-only/both/drop; (b) tracing PrusaSlicer's existing
  cancellation plumbing (`Print::canceled()`/`Slic3r::CanceledException` in
  `PrintBase.hpp`, `BackgroundSlicingProcess::stop()` calling
  `m_print->cancel()`) and confirming `run_cff_external_slicer()`
  (`CffExternalSlicer.cpp`) currently has zero cancellation awareness — it
  blocks fully synchronously on the child process, and the surrounding
  `print.throw_if_canceled()` calls in `GCode.cpp`'s per-object loop only
  fire before/after each whole-object call, too coarse to interrupt one in
  flight; (c) confirming `cli.py` defaults `--db` to `data/out.sqlite` and
  that `CffExternalSlicer.cpp` currently passes no `--db` at all (so it's
  hitting that default by accident, colliding with cff_slicer's own dev use
  of that path) and that `visualization_data.discover_run_db_files()`
  already has a `output/runs/*/slicing.sqlite` scan that a fixed
  `output/runs/prusa/` path would land in for free; (d) confirming nothing
  today launches the Streamlit server — `OrionWebViewPanel` just points at
  a hardcoded URL, flagged as an open item rather than assumed.
  Nothing implemented yet. **Next step**: resolve the Streamlit-lifecycle
  open item, then start with Phase 1 (cancellation) — it's the most
  self-contained, has no dependency on the other phases, and closes a real
  correctness gap (today, hitting Cancel during a CFF slice does not stop
  the external process).
