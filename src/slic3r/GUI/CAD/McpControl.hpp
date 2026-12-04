#ifndef slic3r_GUI_McpControl_hpp_
#define slic3r_GUI_McpControl_hpp_

// MCP control surface: a local JSON-RPC 2.0 server, line-delimited over a Unix domain
// socket (POSIX AF_UNIX on Linux/macOS, Winsock AF_UNIX on Windows 10 1803+), that lets an
// external MCP bridge drive and perceive the Design tab. Off unless the CAD feature is enabled
// in Preferences AND the env var ORCA_CAD_MCP is set:
//   ORCA_CAD_MCP=1                -> /tmp/orca-cad-mcp.sock (POSIX) or
//                                    %LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock (Windows,
//                                    created with an owner-only protected DACL)
//   ORCA_CAD_MCP=/path/to.sock    -> socket at that path (an existing non-socket file there is
//                                    left alone and the server does not start; on Windows, a
//                                    custom directory not restricted to the current user is refused)
// The socket is restricted to the current user and removed at exit. CAD document mutations are
// marshalled onto the wx main thread and run through the SAME CadDocument kernel the GUI uses;
// long-running OpenSCAD subprocess evaluations (`scad_*` tools) run on the MCP worker thread under
// the 30 s process deadline before marshalling only the busy-check and document update onto the
// main thread. `describe_tools` lists all methods. A method that changes the document is refused
// (-32002) while the Design tab is busy with it — a rebuild, an open feature card/dialog, or a
// sketch session.

namespace Slic3r { namespace GUI {

// Start the server thread iff ORCA_CAD_MCP is set. Safe to call once the MainFrame exists —
// the Design panel is built on the first request. No-op when the env var is unset.
void start_mcp_control_if_enabled();

}} // namespace Slic3r::GUI

#endif // slic3r_GUI_McpControl_hpp_
