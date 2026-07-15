///|/ PrusaSlicer is released under the terms of the AGPLv3 or higher
///|/
#ifndef slic3r_CffStreamlitServer_hpp_
#define slic3r_CffStreamlitServer_hpp_

#include <memory>

namespace boost { namespace process { class child; } }

namespace Slic3r { namespace GUI {

// Owns the long-lived `streamlit run streamlit_app.py` child process that serves the
// Orion tab's webview (see CFF_ORION_TAB_PLAN.md Phase 4). Unlike CffExternalSlicer.cpp's
// one-shot, waited-on subprocess, this process is started once at PrusaSlicer GUI startup,
// never waited on, and kept running for the whole session until stop() or destruction.
//
// Reuses the same cff_slicer_python_path/cff_slicer_repo_path Print config options
// CffExternalSlicer.cpp uses for slicing calls -- these are read from the currently
// edited print preset at start() time via wxGetApp().preset_bundle.
class CffStreamlitServer
{
public:
    CffStreamlitServer();
    ~CffStreamlitServer();

    CffStreamlitServer(const CffStreamlitServer &) = delete;
    CffStreamlitServer &operator=(const CffStreamlitServer &) = delete;

    // Asks the OS for a free ephemeral TCP port and remembers it, without holding it open
    // or spawning anything yet. Exists as its own step (separate from start()) because
    // OrionWebViewPanel's constructor needs to know the port to build its URL, and that
    // constructor runs (as part of MainFrame construction) before the print preset config
    // start() depends on has been loaded. Deliberately never an OS-common/well-known port
    // like 8080/8000 -- picking a fresh one every run is what avoids silently talking to a
    // stale leftover server from a previous session. Safe to call at most once; later calls
    // are a no-op. On failure (logged as a warning), port() stays 0 and start() no-ops.
    void reserve_port();
    // The port reserve_port() picked, or 0 if it hasn't been called yet or failed.
    int port() const { return m_port; }

    // Spawns the server (using the port reserve_port() already picked) if configuration
    // allows it. Missing python/repo path configuration, paths that don't exist, or a
    // launch failure are logged as a warning and otherwise ignored -- this must never fail
    // or block PrusaSlicer startup; on failure the Orion tab will simply show a connection
    // error. Safe to call at most once per instance; a second call while already running is
    // a no-op.
    void start();

    // Stops the server if running: sends a graceful stop request first (SIGTERM on POSIX,
    // which cff_slicer's Streamlit process has been confirmed to shut down cleanly on with
    // no leftover child processes), falling back to a hard terminate() if it doesn't exit
    // promptly. Safe to call multiple times and when never started.
    void stop();

private:
    // Owns the stdout/stderr capture pipes and their reader threads (see .cpp) -- kept out
    // of this header so it doesn't need to include the full <boost/process.hpp>/<thread>.
    struct Io;

    int m_port{ 0 };
    std::unique_ptr<boost::process::child> m_child;
    std::unique_ptr<Io> m_io;
};

}} // namespace Slic3r::GUI

#endif
