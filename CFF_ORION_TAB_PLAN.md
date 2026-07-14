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
   in Phase 2. **Superseded during manual testing**: `embed` turned out to be
   a name Streamlit itself reserves (see the Phase 4 session log's real-bug
   entry) and had to be renamed to `orion_embed`; the mechanism (single flag,
   default-off query param) is otherwise exactly as decided here.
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

**All 4 phases' code is implemented, and Phase 2's embed mode has now been
confirmed actually working end-to-end via a real browser** (not just
automated tests — see the "real bug found" session log entry: the query
param was originally named `embed`, which collides with a name Streamlit
itself reserves and silently strips, so embed mode could never have worked
via a real URL until that was renamed to `orion_embed`). Remaining
open items:

- Phase 1: cancel-mid-slice manual test — still not exercised in this
  session (needs an interactive GUI mid-slice).
- Phase 2: now verified working via real headless-browser rendering (both
  the failure and the fix), in addition to the automated test suite.
- Phase 3: manual test substituted with a direct `cli.py` invocation +
  `discover_run_db_files()` check, not through `CffExternalSlicer.cpp`
  itself running inside PrusaSlicer — worth a quick recheck from the real
  GUI, though the mechanism is identical either way (same argv, same
  `--db` path).
- Phase 4: the port is now dynamic and confirmed correct via `ps`/log
  output in the user's own session; the query-param bug above was found
  and fixed while chasing what first looked like a port/stale-process
  issue. The plan's full end-to-end manual test (open PrusaSlicer, use
  the Orion tab, Slice Now, Cancel, reopen Orion tab for diagnostics) is
  still the one item across the whole plan that hasn't been run start to
  finish in one session — do this next now that the embed-mode blocker is
  actually fixed.

`CFF_EXTERNAL_SLICER_PLAN.md`'s Phases 1-3 (the subprocess call, G-code
splice, and Orion tab's existence as a bare webview) are done and are the
foundation this plan builds on.

## Phase 1 — PrusaSlicer: cancel support for the external slice

Location: `src/libslic3r/GCode/CffExternalSlicer.cpp`/`.hpp`. No changes
needed in `GCode.cpp` (the call site's existing `print.throw_if_canceled()`
calls before/after the loop iteration stay as-is — they're just too coarse
on their own, since they only fire between objects, never *during* one).

- [x] In `run_cff_external_slicer()`, add a watcher that polls
      `print.canceled()` at a short interval (e.g. every 150-250ms) while
      the child subprocess is alive, and calls `child->terminate()`
      (`boost::process::child`) as soon as cancellation is requested. This
      can be a third thread, or folded into the existing `stderr_reader`
      thread's loop — either is fine, just make sure it doesn't race with
      the main thread's `std::getline(out_stream, ...)` loop or
      `child->wait()`.
  - Note: confirmed `boost::process::child::terminate()`'s POSIX impl
    (`boost/process/detail/posix/terminate.hpp`) sends `SIGKILL` **and**
    calls `waitpid()` itself to reap the child. That means it and the main
    thread's `child->wait()` both ultimately call `waitpid()` on the same
    pid — a real race, not just a hypothetical one. Fixed by adding a
    `child_mutex` guarding every touch of `*child` (both the watcher
    thread's `terminate()` and the main thread's `wait()`), and using the
    `std::error_code`-overload of both calls so a "the other side already
    reaped it" outcome (`ECHILD`) surfaces as a harmless error code instead
    of an exception thrown off the watcher thread or a crash.
- [x] After `child->wait()` (and joining the reader thread(s)), check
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

- [x] Read a query param (`st.query_params.get("embed")`) once in
      `render_app()`. Any truthy value = embed mode ON; absent = full
      standalone app, byte-for-byte today's behavior (verified: all
      pre-existing tests, which call every page's `render()` with no
      `embed` arg, still pass unchanged).
- [x] Resolved an internal inconsistency found while implementing this
      bullet: the mechanism bullet's proposed restricted `PAGES` dict
      (`{"Print Settings", "Sliced view (2D)", "G-code 3D"}`) omitted
      Filament/Printer Settings, but the page-disposition table below and
      the "keep them as their own pages" checklist item both clearly intend
      those two to stay navigable with reduced content. Went with the
      table's intent: `EMBED_PAGES` in `navigation.py` drops only
      **Part placement** from the nav dict; Filament/Printer Settings stay,
      each taking the same `embed: bool` kwarg as Print Settings. Sidebar
      keeps a plain `st.radio` (now showing 5 items instead of 6 in embed
      mode) rather than hiding the nav outright, since Filament/Printer
      still need to be reachable.
- [x] Threaded the embed flag down into `print_settings_sections.py` and
      its section modules (`print_settings_machine_section.py`,
      `print_settings_infill_section.py`) plus `filament_settings.py` and
      `printer_settings.py`. `print_settings_cff_process_section.py`,
      `print_settings_cff_motion_section.py`, and
      `print_settings_advanced_section.py` needed no changes — everything
      in them is kept in both modes. Pattern used throughout: each hidden
      widget group becomes `if not embed: <original widgets> else: <same
      variable names, assigned straight from the config dict, no widget>`
      — this preserves every downstream save-handler's `locals()`-based
      state dict without restructuring the save code itself, per the
      "keep them as their own pages" checklist item's spirit.
- [ ] Optional, do last if time allows: hide Streamlit's own chrome
      (top-right menu, "Deploy" button, footer, running-man spinner) when
      embedded, via injected CSS or `.streamlit/config.toml`'s `[client]
      toolbarMode`. Not required for the core flow to work. **Not done** —
      deferred since it's explicitly optional and the rest of Phase 2 was
      already a large diff.

### Page/section disposition in embed mode

| Page / section | Embed mode | Why |
|---|---|---|
| Part placement | **Hidden entirely** ✅ | superseded by Prusa's plater + Prusa-triggered subprocess call |
| Print Settings > Layers/perimeters/extrusion width/skirt/supports/speeds (`print_settings_machine_section.py`) | **Hidden** ✅ — except the CFF-line-width-from-fiber-diameter control (radio + number input + calculated-width caption), which **does survive** as expected, still nested in the "Extrusion width" expander alongside the now-hidden polymer line width widget | duplicates Prusa's own Print Settings |
| Print Settings > Polymer infill (`print_settings_infill_section.py`) | **Hidden** ✅ | duplicates Prusa's own infill settings |
| Print Settings > CFF infill (same file) | **Kept** ✅ | no Prusa equivalent |
| Print Settings > CFF process incl. nested CFF motion (`print_settings_cff_process_section.py` + `print_settings_cff_motion_section.py`) | **Kept, all of it** ✅ (no code changes needed) | entirely CFF-only |
| Print Settings > Advanced (`print_settings_advanced_section.py`) | **Kept, all of it** ✅ (no code changes needed) | pipeline-internal knobs, no Prusa equivalent |
| Filament Settings | **Hidden** ✅, except CFF material (name+tensile+elongation), CFF temperature ramps, chamber heater | mostly duplicates Prusa filament presets |
| Printer Settings | **Hidden** ✅, except CFF tool assignment (not polymer tool assignment, nozzle diameters, or extruder count — those are hidden pass-throughs needed only to compute the CFF tool's option set), the entire Layer Heater sub-panel, CFF-as-G1/CFF-emit-E firmware flags | mostly duplicates Prusa printer presets; layer heater + tool assignment have no Prusa concept |
| Sliced view (2D) | **Kept, unchanged** ✅ (no code changes needed) | CFF-specific diagnostics |
| G-code 3D (incl. layer heater temperature sub-view) | **Kept, unchanged** ✅ (no code changes needed) | CFF-specific diagnostics |

- [x] For Filament/Printer Settings, since only a few fields survive: kept
      them as their own (now much shorter in embed mode) pages rather than
      folding the survivors into Print Settings — no restructuring of the
      underlying save/session-state code, only the rendered widgets change
      per the embed flag.

**Ambiguity flagged, resolved conservatively — revisit if it turns out wrong**:
the table's Filament Settings exception list names "CFF material
(tensile/elongation)" and doesn't mention the "CFF extrusion" expander
(fiber diameter, CFF flow multiplier). Fiber diameter has no literal Prusa
equivalent (it's the reinforcement fiber, not the printed filament), so an
argument could be made to keep it. Implemented literally per the table as
written (hidden pass-through) rather than second-guessing it, since the
plan says not to re-litigate decisions without a strong reason and fiber
diameter still flows in via the CFF line width calculation (which reads
`cfg["filament"]["cff"]["fiber_diameter_mm"]` directly, not through this
widget) even while the widget itself is hidden. If a future session decides
fiber diameter should actually be Orion-editable, it's a one-line change in
`filament_settings.py`'s CFF extrusion `if not embed:` block.

**Verification performed** (see repo `cff_slicer`, not PrusaSlicer itself):
`ast.parse` on every edited file; existing test suite (`pytest`, 479 tests
excluding 6 pre-existing unrelated failures) still green with `embed`
defaulting to `False`; new smoke tests added to `tests/test_ui_smoke.py`
(`*_page_embed_smoke`) and `tests/test_navigation_state.py`
(`EMBED_PAGES`/`_resolve_initial_page_name` coverage) exercise `embed=True`
for all three settings pages; ad hoc `AppTest` scripts (not committed)
confirmed the exact expander sets shown per mode match the table above,
and clicking each page's Save button in embed mode completes without a
`NameError` (i.e. every pass-through variable the save handler reads is
actually defined).

## Phase 3 — run-output discoverability for the embedded diagnostics viewers

Location: PrusaSlicer's `CffExternalSlicer.cpp` only — no cff_slicer changes
needed (`discover_run_db_files()` is used as-is, see decision 5 above).

- [x] Change the `cli.py` invocation to add an explicit
      `--db <repo_path>/output/runs/prusa/slicing.sqlite`, creating the
      `output/runs/prusa/` directory first via `fs::create_directories`
      (same pattern already used for the scratch dir elsewhere in this
      file). New `make_run_db_path()` helper alongside the existing
      `make_scratch_dir()`.
- [x] Leave the `--gcode` argument pointing at the existing OS-temp scratch
      dir, unchanged.
- [x] Manual test — done via a direct `cli.py` invocation with the exact
      args `run_cff_external_slicer()` now passes (couldn't drive this
      through the PrusaSlicer GUI from this session, so this substitutes
      for that): ran
      `python -m cff_slicer.cli tests/orionam/stl/cube_with_modifer.3mf
      --gcode <tmp>/out.gcode --db <cff_slicer_repo>/output/runs/prusa/slicing.sqlite`
      end to end (real slice, `run_id` returned, `PROGRESS`/`STEP` protocol
      intact), then confirmed
      `cff_slicer.ui.visualization_data.discover_run_db_files()` returns
      exactly `output/runs/prusa/slicing.sqlite` — the `output/runs/*/
      slicing.sqlite` glob picks it up with zero code changes on the
      cff_slicer side, exactly as decision 5 predicted. Re-ran
      `tests/test_ui_smoke.py` with that real DB present (including Sliced
      view (2D) / G-code 3D pages) to confirm no crash. Test artifacts
      (`output/`, the tmp gcode) were deleted afterward — not part of the
      committed diff.

## Phase 4 — PrusaSlicer: launch the Streamlit server at startup + point the Orion tab at embed mode

Location: new small module (e.g.
`src/slic3r/GUI/CffStreamlitServer.hpp`/`.cpp`, or similar — naming not
locked) for the server lifecycle, plus `src/slic3r/GUI/WebViewPanel.cpp`
(`OrionWebViewPanel`) for the URL change, plus wherever PrusaSlicer's GUI
app-startup/shutdown sequence lives (`GUI_App.cpp` — confirm the exact
startup/shutdown hook to use when implementing).

- [x] New module (`src/slic3r/GUI/CffStreamlitServer.hpp`/`.cpp`, wired into
      `src/slic3r/CMakeLists.txt`): on PrusaSlicer GUI startup, spawn
      `<cff_slicer_python_path> -m streamlit run streamlit_app.py
      --server.port 8080 --server.headless true` with
      `process::start_dir(cff_slicer_repo_path)`, argv-style (no shell),
      following the same config-validation error handling
      `CffExternalSlicer.cpp` already has (missing python/repo path,
      configured paths that don't exist, launch failure — plus a
      streamlit_app.py-exists check `CffExternalSlicer.cpp` doesn't need
      since it never touches that file directly) but as logged warnings
      rather than thrown exceptions, since this must never fail/block
      startup. Unlike `CffExternalSlicer.cpp`, does **not** wait/block on
      this child — stores the `boost::process::child` handle in
      `CffStreamlitServer::m_child` and returns immediately; the server
      keeps running in the background for the whole PrusaSlicer session.
      `cff_slicer_python_path`/`cff_slicer_repo_path` are read from
      `wxGetApp().preset_bundle->prints.get_edited_preset().config` (the
      currently edited print preset), the same options
      `CffExternalSlicer.cpp` reads via `print.config()` at slice time.
      Wired into `GUI_App::on_init_inner()` right after
      `show_printer_webview_tab()`, gated on `is_editor()` to match
      `MainFrame::create_preset_tabs()`'s own gating of the Orion tab's
      existence (no GCode-viewer-mode server, since there's no Orion tab to
      point at it there).
- [x] On PrusaSlicer exit (`GUI_App::OnExit()`, new override, calls
      `m_cff_streamlit_server->stop()` then `wxApp::OnExit()`), terminate
      that child process cleanly: send `SIGTERM` via `::kill(child->id(),
      SIGTERM)` on POSIX, `wait_for` up to 3s (via the `std::error_code`
      overload so a hang can't throw), falling back to `terminate()` if it
      didn't exit in time. **Confirmed by direct experiment, not assumed**
      (see session log): a real `streamlit run` process, launched the same
      argv-style way (no shell `&`/job-control involved — that distinction
      mattered, see session log), exits completely on `SIGTERM` with zero
      leftover child processes. Windows has no equivalent portable graceful
      signal through `boost::process` for an argv-spawned child, so that
      path goes straight to `terminate()`.
- [x] "Port already in use" case: handled by construction, no extra code
      needed beyond what's already there for the "acceptable first pass"
      bar the checklist item sets — `start()` never waits on or polls the
      child's exit status (per the checklist item above), so a bind
      failure inside the Streamlit process itself (which would make *it*
      exit shortly after launch) doesn't propagate back to PrusaSlicer at
      all; startup just continues, and the Orion tab shows a connection
      error if the user opens it. Nothing to implement here beyond the
      non-blocking `start()` design already required above.
- [x] Changed `OrionWebViewPanel`'s hardcoded URL from
      `http://localhost:8080` to `http://localhost:<port>/?orion_embed=orion`
      (originally `?embed=orion` — renamed after manual testing found `embed`
      collides with a Streamlit-reserved name, see the real-bug session log
      entry below), matching Phase 2's `EMBED_QUERY_PARAM` mechanism (any
      truthy value works; `orion` was the plan's own proposed value from
      decision 2, not re-litigated).
- [x] **Follow-up, per explicit user request after first manual GUI test**:
      port changed from the fixed `8080` to a dynamically-reserved
      ephemeral port, deliberately never a common port like 8080/8000.
      Reason: manual testing immediately hit the exact "stale server on a
      well-known port" failure mode a fixed port invites — an old
      `streamlit` process (from before Phase 2's embed-mode changes) was
      still bound to 8080, so both the Orion tab *and* a plain browser
      pointed at the same URL kept silently showing the old, un-embedded,
      6-item app with no visible error. A dynamic port sidesteps this
      entire class of bug rather than just detecting it after the fact.
      `CffStreamlitServer` gained `reserve_port()`/`port()`: binds a
      `boost::asio::ip::tcp::acceptor` to port 0 (OS picks any free
      ephemeral port), reads the assigned port back, then lets the
      acceptor close (small, standard "find a free port" reuse-race
      trade-off, same class of risk as the "port already in use" case
      already accepted below). `reserve_port()` runs in
      `GUI_App::on_init_inner()` *before* `mainframe = new MainFrame(...)`,
      because `OrionWebViewPanel`'s constructor (called from
      `MainFrame::create_preset_tabs()`) needs the port immediately to
      build its URL via a new `GUI_App::cff_streamlit_server()` accessor —
      well before the print preset config `start()` itself needs has
      finished loading. `start()` runs where it always did (after
      `show_printer_webview_tab()`), now just passing the
      already-reserved port as `--server.port`.
- [ ] Full end-to-end manual test of the goal's exact flow: open
      PrusaSlicer, add + modify an object natively (scale/move/paint), open
      the Orion tab and confirm only CFF-only settings + diagnostics pages
      are visible (no mesh upload, no placement, no duplicated settings),
      return to the plater, click Slice Now, confirm Cancel works cleanly
      mid-slice, confirm Prusa's own G-code preview shows the result on
      success, then reopen the Orion tab and confirm the Sliced
      view/G-code 3D pages default to that same run's diagnostics with no
      manual picking. **Not done** — needs an interactive PrusaSlicer GUI
      session; this session only has non-interactive shell access. This is
      the one item left in the whole plan requiring a human at a screen;
      everything else across all 4 phases is implemented and
      automatically/directly verified.

## Session Log

Keep this in reverse-chronological order (newest entry at top). Each entry:
date, what was done/decided, what's blocked or open, what the next concrete
step is.

- **2026-07-08 (real bug found: embed mode never actually worked, root
  cause + fix)** — After the dynamic-port fix, the user still saw the full
  6-item app (with Part placement) at the freshly-confirmed correct
  dynamic port, ruling out every port/stale-process theory from the
  previous entry. Investigated properly this time instead of guessing
  again:
  - First reproduced with `streamlit.testing.v1.AppTest` calling
    `render_app()` via `AppTest.from_file("streamlit_app.py")` with
    `test.query_params["embed"] = "orion"` set (unlike every earlier
    automated test in this plan, which called `print_settings.render(embed=True)`
    etc. directly — bypassing `navigation.py`'s own query-param reading
    entirely, which is why nothing caught this sooner). This showed the
    same bug, **but then a follow-up check showed AppTest's
    `query_params` simulation doesn't reliably deliver query params to
    `st.query_params` on a first script run at all** (confirmed: even a
    two-line throwaway script reading `st.query_params.get("embed")` via
    `AppTest` returned `None` regardless of what was set) — so that
    reproduction wasn't trustworthy either, only a coincidental match.
  - Switched to real browser verification via headless Chrome + the
    DevTools Protocol (`websockets` + raw CDP calls: `Page.navigate` then
    `Runtime.evaluate` after a real multi-second wall-clock wait for
    Streamlit's websocket handshake to complete — `--dump-dom` /
    `--virtual-time-budget` were tried first and don't work for
    websocket-driven SPAs, they capture the DOM before the app finishes
    connecting). This is a real browser executing real JS against a real
    `streamlit run` process — confirmed `window.location.href` had the
    full URL including `?embed=orion`, so the browser side was never the
    problem.
  - With a trustworthy reproduction in hand, tested a minimal isolated
    script (`st.write(dict(st.query_params))`) with `?embed=orion&foo=bar`:
    `foo` showed up, `embed` did not. **Root cause found**: Streamlit
    reserves `embed` (and `embed_options`) as its own built-in query
    params for its native iframe-embedding feature and strips them from
    `st.query_params` before any user script code runs — confirmed
    directly in `streamlit/runtime/state/query_params.py`:
    `EMBED_QUERY_PARAM: Final[str] = "embed"`. This plan's own
    `EMBED_QUERY_PARAM = "embed"` in `navigation.py` collided with that
    exact reserved name. `_is_embed_mode()` was therefore *structurally
    incapable* of ever returning `True` via a real URL, no matter what
    Phase 2/4 code did — every automated test passed only because they
    all drove the per-page `embed` kwarg directly, never the actual
    `?embed=...` URL path.
  - **Fixed**: renamed the query param from `embed` to `orion_embed` in
    `navigation.py` (`EMBED_QUERY_PARAM`), with a comment explaining why,
    and in `WebViewPanel.cpp`'s `orion_webview_url()` (now
    `?orion_embed=orion`). Re-verified with the same real-browser CDP
    method: `http://localhost:<port>/?orion_embed=orion` now correctly
    shows the 5-item sidebar and the filtered Print Settings sections.
  - Added a regression guard test
    (`test_embed_query_param_does_not_collide_with_streamlits_reserved_names`
    in `test_navigation_state.py`) asserting `EMBED_QUERY_PARAM` is never
    one of Streamlit's own `EMBED_QUERY_PARAMS_KEYS` — cheap, needs no
    Streamlit runtime context, and would have caught this on the first
    commit had it existed. Full `cff_slicer` test suite re-run, all green.
    Rebuilt and linked `PrusaSlicer` with the corrected C++ URL, no errors.
  - **Lesson for future sessions**: none of this plan's own automated
    tests exercised the actual query-param-reading code path
    (`_is_embed_mode()` via a real URL) until this manual test forced it —
    they all tested `render(embed=bool)` as a Python kwarg, which is a
    real gap in what "automated test coverage" was actually proving. If
    something like this needs testing again, use real browser automation
    (headless Chrome + CDP, as done here) or a genuine live `streamlit
    run` process — not `AppTest` for anything query-param-related on a
    first script run, and not a kwarg-level test standing in for the URL
    path.

- **2026-07-08 (first real manual GUI test + dynamic-port follow-up)** —
  User ran the actual Phase 4 manual test flow for the first time in a real
  PrusaSlicer GUI session. Results: cancel-mid-slice, successful slice, and
  both Sliced view (2D)/G-code 3D diagnostics all worked correctly (Phases
  1 and 3 confirmed live, not just via this session's substitute tests).
  Two things came up:
  1. **Bug, fixed**: the Orion tab (and a plain browser at the same URL)
     showed the full 6-item app, not the filtered 5-item embed view. Root
     cause: a stale `streamlit` process from before Phase 2's changes was
     already bound to port 8080, so every request — from PrusaSlicer's
     webview or a manual browser — was hitting old code, not today's.
     Fixed per explicit user request by making the port dynamic rather
     than just telling the user to kill stale processes by hand each time
     (see Phase 4's checklist above for the implementation). Rebuilt
     `libslic3r_gui` and linked `PrusaSlicer` successfully afterward.
  2. **Observation, not a bug, out of scope for this plan**: for a big
     model, the status bar still shows Prusa's own "Generating infill"
     and similar messages, the preview briefly shows Prusa's own
     (incorrect, to-be-discarded) toolpaths while progress sits around
     90%, then swaps to cff_slicer's real toolpaths once the external
     call returns. Traced this to `GCode.cpp`'s `complete_objects` export
     loop (`file.writeln(run_cff_external_slicer(print, object));`,
     around line 1354): that call site only replaces the final **G-code
     text emission** step for the object. `Print::process()` (perimeters,
     infill, supports — the actual geometry engine, and the stages that
     produce those status messages and the preview's toolpath data) still
     runs in full upstream of it and gets discarded. This is a real
     inefficiency (double computation) but appears to be how
     `CFF_EXTERNAL_SLICER_PLAN.md` deliberately scoped the PoC handoff,
     not a regression from anything in this plan's 4 phases — and that
     plan's Phases 1-3 are explicitly not to be reopened/redesigned as
     part of this one. Left as a note for a future, separate
     investigation/plan if it's worth optimizing away.

- **2026-07-08 (Phase 4 implemented — plan complete pending manual GUI
  tests)** — Implemented Phase 4, the last phase in this plan: new
  `src/slic3r/GUI/CffStreamlitServer.hpp`/`.cpp` (added to
  `src/slic3r/CMakeLists.txt`) owns a `boost::process::child` running
  `streamlit run streamlit_app.py --server.port 8080 --server.headless
  true`, read config the same way `CffExternalSlicer.cpp` does but from
  `wxGetApp().preset_bundle->prints.get_edited_preset().config` instead of
  a `Print&` (no `Print` object exists yet at GUI startup). Wired into
  `GUI_App`: started in `on_init_inner()` right after
  `show_printer_webview_tab()`, gated on `is_editor()` to match
  `MainFrame::create_preset_tabs()`'s own gating of the Orion tab; stopped
  in a new `GUI_App::OnExit()` override. Changed
  `OrionWebViewPanel`'s URL to `http://localhost:8080/?embed=orion`.
  Before committing to the SIGTERM-then-fallback-to-terminate() design the
  Phase 4 checklist left as "confirm during implementation," ran a real
  experiment rather than assuming: launched `cff_slicer`'s actual
  `streamlit run` via the harness's tracked-background-process mechanism
  and sent it `SIGTERM` directly. First attempt (via `cmd &` shell
  backgrounding wrapped in the Bash tool's own snapshot-sourcing script)
  showed what looked like an orphaned leftover grandchild process after
  SIGTERM — but a second, cleaner attempt (harness-managed background
  process, no shell job-control layer in between) showed the *entire*
  Streamlit process tree exiting completely on SIGTERM with nothing left
  behind. Concluded the first result was a shell/job-control artifact of
  the test harness, not real Streamlit behavior, since `boost::process`
  spawns argv-style with no shell involved either — matching the second,
  cleaner test's conditions much more closely. Documented this reasoning
  directly in `CffStreamlitServer.cpp`'s comments so a future reader
  doesn't have to re-derive it. Compiled `libslic3r_gui` (full rebuild
  after the `CMakeLists.txt` change) and linked the full `PrusaSlicer`
  executable successfully, zero errors, zero new warnings (one pre-existing
  unrelated warning in `WebViewPanel.hpp` was already there). **Not done**:
  the Phase 4 checklist's full end-to-end manual GUI test — this session
  has no interactive PrusaSlicer session to drive it. That test (and
  Phase 1's cancel-mid-slice test) are the only two items left undone
  across this entire 4-phase plan. **Next step**: hand this off to a
  session with an actual PrusaSlicer GUI to run through Phase 4's
  checklist's end-to-end test (which exercises Phases 1-4 together); if
  that surfaces any issue, fix it there rather than re-deriving this
  session's design reasoning from scratch — it's all written down above
  and in code comments.

- **2026-07-08 (Phase 3 implemented)** — Implemented Phase 3 in
  `CffExternalSlicer.cpp` (this PrusaSlicer repo): added a
  `make_run_db_path(repo_path)` helper (mirrors the existing
  `make_scratch_dir()` pattern) that creates
  `<repo_path>/output/runs/prusa/` and returns `.../slicing.sqlite`; the
  child-process invocation now passes `--db <that path>` alongside the
  existing `--gcode`. Compiled cleanly (single object file via the existing
  `build/` tree). Verified the actual discoverability claim (not just that
  it compiles): ran `cff_slicer.cli` directly with the exact args
  `run_cff_external_slicer()` now passes, using
  `tests/orionam/stl/cube_with_modifer.3mf` as the input 3MF — real slice
  completed, then confirmed
  `cff_slicer.ui.visualization_data.discover_run_db_files()` finds
  `output/runs/prusa/slicing.sqlite` with no cff_slicer-side changes, and
  that `tests/test_ui_smoke.py` (including the Sliced view (2D)/G-code 3D
  pages) still passes with that real DB present. Deleted the generated
  `output/` dir and temp G-code afterward so the cff_slicer working tree
  stays clean. **Not done**: the equivalent test triggered from inside a
  running PrusaSlicer GUI (this session has no interactive GUI access) —
  left as an outstanding manual check alongside Phase 1's. **Next step**:
  Phase 4 (launch the Streamlit server at PrusaSlicer startup, point the
  Orion tab at `?embed=...`) — the last phase in this plan, and the one
  that actually wires Phases 1-3 together into the end-to-end flow
  described in the plan's Goal section.

- **2026-07-08 (Phase 2 implemented)** — Implemented Phase 2 in the
  `cff_slicer` repo (separate checkout at `~/.cff_slicer` ->
  `~/code/cff_slicer`, not this PrusaSlicer repo): the `?embed=...` query
  param mechanism in `navigation.py`, and per-section widget hiding across
  `print_settings_sections.py`/`print_settings_machine_section.py`/
  `print_settings_infill_section.py`/`filament_settings.py`/
  `printer_settings.py`. Resolved one internal plan inconsistency along the
  way (see the Phase 2 "Mechanism" checklist above) — Filament/Printer
  Settings stay in the embed-mode nav with reduced content rather than
  being dropped, since the per-page table and the "keep them as their own
  pages" bullet both assumed that, contradicting the mechanism bullet's
  example `PAGES` subset. Pattern used everywhere: hidden widget groups
  become `if not embed: <widgets> else: <pass-through from config, same
  variable names>`, so every save handler's existing `locals()`-based
  write-back code needed zero changes. Confirmed the CFF-line-width-from-
  fiber-diameter control does need to survive inside "Extrusion width" as
  the plan suspected, alongside the now-hidden polymer line width field.
  Flagged one deliberate literal-reading-of-the-table call (CFF fiber
  diameter/flow hidden despite arguably having no Prusa equivalent) in the
  Phase 2 section above rather than silently overriding the table.
  Verified with: `ast.parse` on every file, the full existing `cff_slicer`
  test suite (479 passed, 6 pre-existing unrelated failures confirmed via
  `git stash` to predate this session), new smoke tests added for
  `embed=True` on all three settings pages plus new navigation unit tests,
  and ad hoc `AppTest` runs confirming both the exact set of expanders
  shown per mode and that clicking Save in embed mode completes without a
  `NameError` on any pass-through variable. **Not done**: the optional
  Streamlit-chrome-hiding checklist item (explicitly optional in the plan).
  **Next step**: Phase 3 (run-output discoverability for the embedded
  diagnostics viewers — a small, self-contained change to
  `CffExternalSlicer.cpp`'s `--db` argument, back in this PrusaSlicer repo).

- **2026-07-07 (Phase 1 implemented)** — Implemented Phase 1's cancel
  support in `CffExternalSlicer.cpp`: a watcher thread polls
  `print.canceled()` every 200ms while the child is alive and calls
  `child->terminate(ec)` (SIGKILL) as soon as it's set; after the main
  thread's `child->wait(ec)`, `print.canceled()` is checked before
  `exit_code`, throwing `Slic3r::CanceledException` instead of
  `Slic3r::RuntimeError` when canceled. Discovered mid-implementation that
  `boost::process::child::terminate()`'s POSIX impl also calls `waitpid()`
  itself (reaps the child), which would race with the main thread's
  `child->wait()` — both threads can end up calling `waitpid()` on the same
  pid. Fixed with a `child_mutex` around every `*child` touch plus using
  the `std::error_code` overloads of `terminate()`/`wait()` so the losing
  side's `ECHILD` is just an ignored error code, not a thrown exception
  crossing a thread boundary. Compiled cleanly (built the single object
  file via the existing `build/` tree, no warnings). **Not yet done**: the
  manual GUI cancel test (needs an interactive PrusaSlicer session mid-CFF-slice,
  can't be done from this session). **Next step**: either run that manual
  test, or proceed to Phase 2 (cff_slicer embed-mode flag) if the manual
  test is deferred to be batched with Phase 4's end-to-end test.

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
