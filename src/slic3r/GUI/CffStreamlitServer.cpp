///|/ PrusaSlicer is released under the terms of the AGPLv3 or higher
///|/
#include "CffStreamlitServer.hpp"
#include "GUI_App.hpp"

#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/process.hpp>

#include <chrono>
#include <string>
#include <system_error>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <sys/types.h>
#endif

namespace process = boost::process;

namespace Slic3r { namespace GUI {

namespace {
namespace fs = boost::filesystem;

// Reads one child stream line-by-line, logging each line at debug level, until the stream
// closes (child exits or is killed). Only visible with verbose logging enabled
// (SLIC3R_LOGLEVEL / --loglevel) -- see item 2 of CFF_REVIEW_FOLLOWUP_PLAN.md.
void log_stream_lines(process::ipstream &stream, const char *label)
{
    std::string line;
    while (std::getline(stream, line))
        BOOST_LOG_TRIVIAL(debug) << label << ": " << line;
}

} // namespace

// Two pipes + two reader threads for the long-lived server's stdout/stderr. Kept as a
// separate struct (rather than direct members) so CffStreamlitServer.hpp doesn't need to
// include the full <boost/process.hpp>/<thread>.
struct CffStreamlitServer::Io
{
    process::ipstream out_stream, err_stream;
    std::thread       stdout_reader, stderr_reader;
};

CffStreamlitServer::CffStreamlitServer() = default;

CffStreamlitServer::~CffStreamlitServer()
{
    stop();
}

void CffStreamlitServer::reserve_port()
{
    if (m_port != 0)
        return;

    try {
        boost::asio::io_context io_context;
        // Binding to port 0 asks the OS to assign any currently-free ephemeral port; reading
        // it back and then letting the acceptor go out of scope (closing the socket) frees
        // the port again for the Streamlit process to bind moments later. Same trick most
        // "find a free port" utilities use; the small reuse race window is an accepted
        // trade-off, same as the "port already in use" handling below.
        boost::asio::ip::tcp::acceptor acceptor(io_context, boost::asio::ip::tcp::endpoint(boost::asio::ip::tcp::v4(), 0));
        m_port = acceptor.local_endpoint().port();
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "Failed reserving a free port for the CFF Orion Streamlit server: " << ex.what();
        m_port = 0;
    }
}

void CffStreamlitServer::start()
{
    if (m_child)
        return;
    if (m_port == 0) {
        BOOST_LOG_TRIVIAL(warning) << "Not starting the CFF Orion Streamlit server: no free port was reserved (see reserve_port()).";
        return;
    }

    const DynamicPrintConfig &config = wxGetApp().preset_bundle->prints.get_edited_preset().config;
    const std::string python_path = config.opt_string("cff_slicer_python_path");
    const std::string repo_path   = config.opt_string("cff_slicer_repo_path");
    if (python_path.empty() || repo_path.empty()) {
        BOOST_LOG_TRIVIAL(warning) << "Not starting the CFF Orion Streamlit server: the CFF slicer Python "
            "interpreter and/or repository path is not configured (Print Settings > CFF > External CFF slicer).";
        return;
    }
    if (! fs::exists(python_path)) {
        BOOST_LOG_TRIVIAL(warning) << "Not starting the CFF Orion Streamlit server: the configured CFF slicer "
            "Python interpreter does not exist: " << python_path;
        return;
    }
    if (! fs::exists(repo_path)) {
        BOOST_LOG_TRIVIAL(warning) << "Not starting the CFF Orion Streamlit server: the configured CFF slicer "
            "repository path does not exist: " << repo_path;
        return;
    }
    if (! fs::exists(fs::path(repo_path) / "streamlit_app.py")) {
        BOOST_LOG_TRIVIAL(warning) << "Not starting the CFF Orion Streamlit server: streamlit_app.py was not "
            "found in the configured CFF slicer repository path: " << repo_path;
        return;
    }

    const std::string port_str = std::to_string(m_port);
    BOOST_LOG_TRIVIAL(info) << "Starting the CFF Orion Streamlit server: " << python_path
        << " -m streamlit run streamlit_app.py --server.port " << port_str << " --server.headless true (cwd " << repo_path << ")";

    m_io = std::make_unique<Io>();
    try {
        m_child = std::make_unique<process::child>(
            python_path, "-m", "streamlit", "run", "streamlit_app.py",
            "--server.port", port_str, "--server.headless", "true",
            process::start_dir(repo_path),
            process::std_out > m_io->out_stream,
            process::std_err > m_io->err_stream);
    } catch (const std::exception &ex) {
        // Must never fail/block PrusaSlicer startup: log and continue, the Orion tab will
        // just show a connection error (see CFF_ORION_TAB_PLAN.md Phase 4).
        BOOST_LOG_TRIVIAL(warning) << "Failed launching the CFF Orion Streamlit server (" << python_path << "): " << ex.what();
        m_child.reset();
        m_io.reset();
        return;
    }

    m_io->stdout_reader = std::thread(log_stream_lines, std::ref(m_io->out_stream), "CFF Orion Streamlit stdout");
    m_io->stderr_reader = std::thread(log_stream_lines, std::ref(m_io->err_stream), "CFF Orion Streamlit stderr");
}

void CffStreamlitServer::stop()
{
    if (! m_child)
        return;

    std::error_code ec;
    if (m_child->running(ec) && ! ec) {
#ifdef _WIN32
        // No portable graceful-stop signal reaches an argv-spawned Windows child through
        // boost::process; go straight to a hard terminate.
        m_child->terminate(ec);
#else
        // Confirmed empirically (see CFF_ORION_TAB_PLAN.md Phase 4 session log) that
        // cff_slicer's Streamlit process shuts down cleanly on SIGTERM with no leftover
        // child processes, unlike CffExternalSlicer.cpp's one-shot cli.py which needs no
        // such courtesy. Fall back to a hard terminate() if it doesn't exit promptly.
        ::kill(m_child->id(), SIGTERM);
        if (! m_child->wait_for(std::chrono::seconds(3), ec) || ec)
            m_child->terminate(ec);
#endif
    }
    m_child.reset();

    if (m_io) {
        // The reader threads exit on their own once the child's stdout/stderr pipes close
        // (which happens as part of process exit above), so this just reaps them.
        if (m_io->stdout_reader.joinable())
            m_io->stdout_reader.join();
        if (m_io->stderr_reader.joinable())
            m_io->stderr_reader.join();
        m_io.reset();
    }
}

}} // namespace Slic3r::GUI
