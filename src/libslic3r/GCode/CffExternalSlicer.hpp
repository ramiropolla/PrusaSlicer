///|/ PrusaSlicer is released under the terms of the AGPLv3 or higher
///|/
#ifndef slic3r_CffExternalSlicer_hpp_
#define slic3r_CffExternalSlicer_hpp_

#include <string>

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

} // namespace Slic3r

#endif
