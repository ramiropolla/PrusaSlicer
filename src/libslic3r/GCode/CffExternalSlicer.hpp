///|/ PrusaSlicer is released under the terms of the AGPLv3 or higher
///|/
#ifndef slic3r_CffExternalSlicer_hpp_
#define slic3r_CffExternalSlicer_hpp_

#include <future>
#include <string>
#include <unordered_map>

namespace Slic3r {

class Print;
class PrintObject;

// Hands a whole CFF-enabled object off to the external `cff_slicer` tool (a separate
// project, see CFF_EXTERNAL_SLICER_PLAN.md) and returns the complete Prusa-flavor G-code
// text it produced for the object body. The caller is still responsible for wrapping the
// returned text with PrusaSlicer's own global start G-code, end G-code, and
// between-objects G-code.
//
// Writes the current project to a scratch 3MF, spawns
// `<cff_slicer_python_path> -m cff_slicer.cli <3mf> --gcode <out.gcode> --db
// <cff_slicer_repo_path>/output/runs/prusa/slicing.sqlite` with its working directory set
// to cff_slicer_repo_path, and streams the child's stdout for the `PROGRESS <float>` /
// `STEP <text>` protocol, forwarding it to print.set_status(). The fixed --db path lands
// in the same output/runs/*/slicing.sqlite tree cff_slicer's own Streamlit viewers already
// scan (sorted by mtime), so it surfaces there as the default/most-recent run with no
// manual DB-path entry; it is overwritten on every call (single-run history only).
//
// While the child is alive, polls print.canceled() and kills the child as soon as
// cancellation is requested (SIGKILL on POSIX; cli.py needs no graceful shutdown).
//
// Throws Slic3r::CanceledException if print.canceled() becomes true during the call.
// Throws Slic3r::RuntimeError on any other failure: missing python/repo path
// configuration, subprocess launch failure, non-zero exit code, or a missing/unreadable
// output G-code file. print is non-const because reporting progress and checking
// cancellation call its (non-const) set_status()/canceled().
std::string run_cff_external_slicer(Print &print, const PrintObject &object);

// Owns the in-flight (or already completed) external-CFF-slicer jobs for one
// Print::process() + G-code-export cycle. run_cff_external_slicer() only reads the raw
// model + config (see above), nothing Print::process()'s own perimeters/infill/supports
// pipeline computes, so the two have no real data dependency even though the pipeline
// happens to run first today. Print::process() calls start_all() as early as possible so
// every object's external slicer subprocess runs concurrently with that (otherwise
// unchanged) native pipeline instead of waiting for it to finish, and GCode.cpp's export
// calls get_result() at the point that used to call run_cff_external_slicer() directly, to
// wait on/collect the (by then likely already-finished) result instead of starting fresh.
// See CFF_REVIEW_FOLLOWUP_PLAN.md item 8.
class CffExternalSlicingJobs
{
public:
    void start_all(Print &print);

    // Blocks until the result for `object` is ready. Falls back to running
    // run_cff_external_slicer() synchronously if `object` has no in-flight job (e.g.
    // start_all() was never called, or was called before `object` existed), so this stays
    // correct even when the early-start path was skipped for any reason.
    std::string get_result(Print &print, const PrintObject &object);

private:
    std::unordered_map<const PrintObject*, std::shared_future<std::string>> m_futures;
};

} // namespace Slic3r

#endif
