///|/ PrusaSlicer is released under the terms of the AGPLv3 or higher
///|/
#include "CffExternalSlicer.hpp"

#include "libslic3r/Print.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Format/3mf.hpp"
#include "libslic3r/Exception.hpp"
#include "libslic3r/format.hpp"
#include "libslic3r/I18N.hpp"

#include <boost/algorithm/string.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/process.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>
#include <thread>

namespace process = boost::process;

namespace Slic3r {

namespace {

namespace fs = boost::filesystem;

// Parses one line of cff_slicer's stdout protocol (see CFF_EXTERNAL_SLICER_PLAN.md,
// decision 8) and forwards it to print.set_status(). Lines that don't match the
// PROGRESS/STEP prefixes (cff_slicer's other, human-readable status prints) are ignored.
class ProgressParser
{
public:
    explicit ProgressParser(Print &print) : m_print(print) {}

    void feed_line(const std::string &line)
    {
        if (boost::starts_with(line, "PROGRESS ")) {
            try {
                m_percent = std::clamp(std::stod(line.substr(9)), 0.0, 100.0);
            } catch (const std::exception &) {
                // Malformed PROGRESS line from cff_slicer; keep the last known percent.
            }
            report();
        } else if (boost::starts_with(line, "STEP ")) {
            m_message = line.substr(5);
            report();
        }
    }

private:
    void report() { m_print.set_status(int(std::lround(m_percent)), _u8L("CFF slicer: ") + m_message); }

    Print     &m_print;
    double     m_percent { 0. };
    std::string m_message;
};

fs::path make_scratch_dir()
{
    boost::system::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / fs::unique_path("cff_slicer-%%%%-%%%%-%%%%-%%%%");
    if (ec)
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed finding a temp directory for CFF external slicing: %1%"), ec.message()));
    fs::create_directories(dir, ec);
    if (ec)
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed creating a temp directory %1% for CFF external slicing: %2%"), dir.string(), ec.message()));
    return dir;
}

std::string read_file(const fs::path &path)
{
    boost::nowide::ifstream ifs(path.string(), std::ios::binary);
    if (! ifs.good())
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed reading the G-code file produced by the external CFF slicer: %1%"), path.string()));
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

} // namespace

std::string run_cff_external_slicer(Print &print, const PrintObject & /* object */)
{
    const PrintConfig &config = print.config();
    const std::string &python_path = config.cff_slicer_python_path.value;
    const std::string &repo_path   = config.cff_slicer_repo_path.value;
    if (python_path.empty() || repo_path.empty())
        throw Slic3r::RuntimeError(_u8L(
            "CFF external slicing requires the CFF slicer Python interpreter and repository path "
            "to be configured (Print Settings > CFF > External CFF slicer)."));
    if (! fs::exists(python_path))
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("The configured CFF slicer Python interpreter does not exist: %1%"), python_path));
    if (! fs::exists(repo_path))
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("The configured CFF slicer repository path does not exist: %1%"), repo_path));

    const fs::path scratch_dir  = make_scratch_dir();
    const fs::path project_3mf  = scratch_dir / "project.3mf";
    const fs::path out_gcode    = scratch_dir / "out.gcode";

    {
        // store_3mf() may repair/modify the model it is given (see Format/3mf.hpp), so
        // hand it a throwaway copy rather than the Print's live model.
        Model model_copy(print.model());
        if (! store_3mf(project_3mf.string().c_str(), &model_copy, &print.full_print_config(), true))
            throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed writing a temporary 3MF project for CFF external slicing: %1%"), project_3mf.string()));
    }

    print.set_status(0, _u8L("CFF slicer: starting"));

    BOOST_LOG_TRIVIAL(info) << "Running external CFF slicer: " << python_path << " -m cff_slicer.cli "
        << project_3mf.string() << " --gcode " << out_gcode.string() << " (cwd " << repo_path << ")";

    process::ipstream out_stream, err_stream;
    std::unique_ptr<process::child> child;
    try {
        child = std::make_unique<process::child>(
            python_path, "-m", "cff_slicer.cli", project_3mf.string(), "--gcode", out_gcode.string(),
            process::start_dir(repo_path),
            process::std_out > out_stream,
            process::std_err > err_stream);
    } catch (const std::exception &ex) {
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed launching the external CFF slicer (%1%): %2%"), python_path, ex.what()));
    }

    // Read stdout and stderr concurrently: reading them one after another on a single
    // thread can deadlock if the child fills the OS pipe buffer of the stream we are not
    // currently blocked on (e.g. a long stderr traceback while we wait on stdout).
    std::string stderr_text;
    std::thread stderr_reader([&err_stream, &stderr_text]() {
        std::string err_line;
        while (std::getline(err_stream, err_line)) {
            stderr_text += err_line;
            stderr_text += '\n';
        }
    });

    ProgressParser progress(print);
    {
        std::string line;
        while (std::getline(out_stream, line))
            progress.feed_line(line);
    }

    child->wait();
    stderr_reader.join();
    const int exit_code = child->exit_code();
    if (exit_code != 0) {
        const std::string msg = stderr_text.empty()
            ? Slic3r::format(_u8L("External CFF slicer failed with exit code %1%."), exit_code)
            : Slic3r::format(_u8L("External CFF slicer failed with exit code %1%:\n%2%"), exit_code, stderr_text);
        BOOST_LOG_TRIVIAL(error) << msg;
        throw Slic3r::RuntimeError(msg);
    }

    if (! fs::exists(out_gcode))
        throw Slic3r::RuntimeError(Slic3r::format(
            _u8L("External CFF slicer finished successfully but did not produce the expected G-code file: %1%"), out_gcode.string()));

    std::string gcode = read_file(out_gcode);
    if (gcode.empty())
        throw Slic3r::RuntimeError(_u8L("External CFF slicer produced an empty G-code file."));

    print.set_status(100, _u8L("CFF slicer: done"));
    return gcode;
}

} // namespace Slic3r
