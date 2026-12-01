# Brief

**Question:** Add to j661 a command layer with history, embedded Lua, a local management server (JSON-RPC over HTTP) and an MCP shim; the editor GUI, scripts and agents share one API over the opened Definition File.

**Purpose:** The person and any agent drive the editor through the same documented API: Lua functions and RPC methods with hints, history (undo/redo/goto), a Console, TOML settings, tests and a self-check.

**Targets:**
- app/projects/lib/arinc661-editor-core (new: command registry, session, history, suggestions, settings)
- app/projects/lib/arinc661-script (new: Lua 5.4.9 from the official tarball + sol2 3.5.0, sandbox, limits, main-thread command queue)
- app/projects/lib/arinc661-rpc (new: JSON-RPC 2.0 over HTTP on 127.0.0.1 with Boost.Asio, nlohmann_json)
- app/projects/lib/arinc661-ui-wx (editor: History and Console panes, settings dialog, RPC start, screenshot provider, command layer instead of direct model edits)
- app/tools/mcp-shim (new: stdlib-only Python MCP server over stdio forwarding to the editor port)

**Constraints:**
- Their request first: C++23/C17, gcc-15, wxWidgets 3.3.4, cpm for every dependency (Lua from the official tarball via DOWNLOAD_ONLY + custom CMake recipe, sol2 via `cpm add`), cross-platform (Win32/MSVC)
- Only write inside app/; nothing inside ~/toolchains/j661fx is opened, read or run (clean room)
- Command layer free of wxWidgets and Lua; scripts never touch the GUI, commands go to the main thread through an event queue; RPC requests run on the GUI thread
- Every executable keeps --screenshot; the Cargo bridge keeps building; no dev servers

**Done when:** cargo build succeeds; ctest covers registry, history (undo/redo/n/goto/script as one entry), sandbox, JSON-RPC parsing and suggestions; J661_SMOKE=rpc opens the port, calls hello, describe, opens sampleFiles/ARINC_WidgetSet1.xml, runs a script (add widget, change parameter, print, undo, redo), gets an error with a hint and a screenshot, and reports ok; the editor shows History and Console panes and the settings dialog; the MCP shim answers initialize/tools/list against a running editor.
