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
// `<cff_slicer_python_path> -m cff_slicer.cli <3mf> --gcode <out.gcode>` with its working
// directory set to cff_slicer_repo_path, and streams the child's stdout for the
// `PROGRESS <float>` / `STEP <text>` protocol, forwarding it to print.set_status().
//
// Throws Slic3r::RuntimeError on any failure: missing python/repo path configuration,
// subprocess launch failure, non-zero exit code, or a missing/unreadable output G-code
// file. print is non-const because reporting progress calls its (non-const) set_status().
std::string run_cff_external_slicer(Print &print, const PrintObject &object);

} // namespace Slic3r

#endif
