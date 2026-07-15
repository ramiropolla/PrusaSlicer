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
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <sstream>
#include <system_error>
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
        } else if (! line.empty()) {
            // Not part of the PROGRESS/STEP protocol (e.g. cli.py's final summary,
            // slicing_runner_impl.py's own diagnostic prints) - only visible with
            // verbose logging enabled (SLIC3R_LOGLEVEL / --loglevel), see item 2 of
            // CFF_REVIEW_FOLLOWUP_PLAN.md.
            BOOST_LOG_TRIVIAL(debug) << "CFF slicer stdout: " << line;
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

// Lands the run DB inside cff_slicer's own output/runs/<label>/slicing.sqlite tree so its
// Streamlit viewers' discover_run_db_files() (which globs output/runs/*/slicing.sqlite,
// sorted by mtime) picks it up as the default/most-recent run automatically. This folder
// is reused/overwritten on every Prusa-triggered slice (single-run history only, see
// CFF_ORION_TAB_PLAN.md decision 5).
fs::path make_run_db_path(const fs::path &repo_path)
{
    fs::path dir = repo_path / "output" / "runs" / "prusa";
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    if (ec)
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed creating the CFF slicer run-output directory %1%: %2%"), dir.string(), ec.message()));
    return dir / "slicing.sqlite";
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

// PrusaSlicer options that cff_slicer's 3MF-embedded-config importer never consumes
// (see cff_slicer/importers/three_mf.py's DIRECT_SETTING_MAPPINGS) -- i.e. once the
// external CFF slicer takes over slicing, these have no effect on the actual output
// even if the user has customized them. Kept as a hand-maintained list mirroring the
// Python side rather than derived automatically, since this mapping changes rarely
// (see CFF_REVIEW_FOLLOWUP_PLAN.md item 5e).
constexpr const char *unconsumed_option_keys[] = {
    "retract_length", "retract_speed", "retract_before_travel",
    "default_acceleration", "perimeter_acceleration", "infill_acceleration", "travel_acceleration",
    "machine_max_jerk_x", "machine_max_jerk_y", "machine_max_jerk_z", "machine_max_jerk_e",
    "machine_max_acceleration_extruding", "machine_max_acceleration_retracting", "machine_max_acceleration_travel",
    "use_relative_e_distances",
    "min_fan_speed", "max_fan_speed", "bridge_fan_speed", "disable_fan_first_layers", "fan_below_layer_time",
    "support_material_threshold", "support_material_angle", "support_material_buildplate_only",
    "layer_gcode", "max_print_height",
};

// Verbose-only (see item 2): warns about options the user has customized that the
// external CFF slicer will silently ignore, so this only shows up with
// SLIC3R_LOGLEVEL/--loglevel turned up, never by default.
//
// Uses the full, preset-merged DynamicPrintConfig (print.full_print_config()) rather
// than the narrower PrintConfig struct print.config() returns: most of the keys below
// (retraction, acceleration/jerk, fan speeds, etc.) live in PrintRegionConfig/
// GCodeConfig/MachineEnvelopeConfig, not PrintConfig itself, so looking them up on the
// static PrintConfig would find no matching member and crash.
void log_unconsumed_options(const DynamicPrintConfig &config)
{
    std::vector<std::string> touched;
    for (const char *key : unconsumed_option_keys) {
        const ConfigOptionDef *def = print_config_def.get(key);
        if (def == nullptr || ! def->default_value || ! config.has(key))
            continue;
        if (config.opt_serialize(key) != def->default_value->serialize())
            touched.emplace_back(key);
    }
    if (! touched.empty())
        BOOST_LOG_TRIVIAL(warning) << "The following PrusaSlicer option(s) are set to non-default "
            "value(s) but have no effect once the external CFF slicer takes over slicing: "
            << boost::algorithm::join(touched, ", ");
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

    log_unconsumed_options(print.full_print_config());

    const fs::path scratch_dir  = make_scratch_dir();
    const fs::path project_3mf  = scratch_dir / "project.3mf";
    const fs::path out_gcode    = scratch_dir / "out.gcode";
    const fs::path run_db       = make_run_db_path(repo_path);

    {
        // store_3mf() may repair/modify the model it is given (see Format/3mf.hpp), so
        // hand it a throwaway copy rather than the Print's live model.
        Model model_copy(print.model());
        if (! store_3mf(project_3mf.string().c_str(), &model_copy, &print.full_print_config(), true))
            throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed writing a temporary 3MF project for CFF external slicing: %1%"), project_3mf.string()));
    }

    print.set_status(0, _u8L("CFF slicer: starting"));

    BOOST_LOG_TRIVIAL(info) << "Running external CFF slicer: " << python_path << " -m cff_slicer.cli "
        << project_3mf.string() << " --gcode " << out_gcode.string() << " --db " << run_db.string()
        << " (cwd " << repo_path << ")";

    process::ipstream out_stream, err_stream;
    std::unique_ptr<process::child> child;
    try {
        child = std::make_unique<process::child>(
            python_path, "-m", "cff_slicer.cli", project_3mf.string(), "--gcode", out_gcode.string(), "--db", run_db.string(),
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

    // Guards every operation on *child: terminate() and wait() both ultimately call
    // waitpid() on the child's pid, and doing that from two threads at once is a race.
    // The mutex forces one to fully finish (including the reap) before the other touches
    // the child at all.
    std::mutex      child_mutex;
    std::atomic<bool> child_done { false };
    std::thread canceler([&child, &print, &child_mutex, &child_done]() {
        while (! child_done.load(std::memory_order_acquire)) {
            if (print.canceled()) {
                std::lock_guard<std::mutex> lock(child_mutex);
                std::error_code ec;
                child->terminate(ec); // SIGKILL on POSIX; cli.py needs no graceful shutdown.
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    });

    ProgressParser progress(print);
    {
        std::string line;
        while (std::getline(out_stream, line))
            progress.feed_line(line);
    }

    std::error_code wait_ec;
    {
        std::lock_guard<std::mutex> lock(child_mutex);
        child->wait(wait_ec);
    }
    stderr_reader.join();
    child_done.store(true, std::memory_order_release);
    canceler.join();

    // A cancel may have raced the child's own natural exit; either way, report it as a
    // graceful cancel, not as a slicing failure, regardless of the resulting exit code.
    if (print.canceled())
        throw Slic3r::CanceledException();

    if (wait_ec)
        throw Slic3r::RuntimeError(Slic3r::format(_u8L("Failed waiting for the external CFF slicer process: %1%"), wait_ec.message()));

    const int exit_code = child->exit_code();
    if (exit_code != 0) {
        const std::string msg = stderr_text.empty()
            ? Slic3r::format(_u8L("External CFF slicer failed with exit code %1%."), exit_code)
            : Slic3r::format(_u8L("External CFF slicer failed with exit code %1%:\n%2%"), exit_code, stderr_text);
        BOOST_LOG_TRIVIAL(error) << msg;
        throw Slic3r::RuntimeError(msg);
    }

    // On success, stderr is normally empty, but log it (verbose-only) rather than
    // silently discarding it - cff_slicer may print non-fatal warnings there.
    if (! stderr_text.empty())
        BOOST_LOG_TRIVIAL(debug) << "CFF slicer stderr:\n" << stderr_text;

    if (! fs::exists(out_gcode))
        throw Slic3r::RuntimeError(Slic3r::format(
            _u8L("External CFF slicer finished successfully but did not produce the expected G-code file: %1%"), out_gcode.string()));

    std::string gcode = read_file(out_gcode);
    if (gcode.empty())
        throw Slic3r::RuntimeError(_u8L("External CFF slicer produced an empty G-code file."));

    print.set_status(100, _u8L("CFF slicer: done"));
    return gcode;
}

void CffExternalSlicingJobs::start_all(Print &print)
{
    // Clearing first (rather than assuming this is only ever called once) makes this safe
    // to call again for a new slicing cycle: destroying a std::shared_future whose shared
    // state came from an std::launch::async call blocks until that task finishes, so this
    // naturally waits out any job left over from a prior, since-abandoned cycle before
    // starting the new one.
    m_futures.clear();
    for (const PrintObject *object : print.objects())
        m_futures.emplace(object, std::shared_future<std::string>(
            std::async(std::launch::async, run_cff_external_slicer, std::ref(print), std::cref(*object))));
}

std::string CffExternalSlicingJobs::get_result(Print &print, const PrintObject &object)
{
    auto it = m_futures.find(&object);
    return it == m_futures.end() ? run_cff_external_slicer(print, object) : it->second.get();
}

} // namespace Slic3r
