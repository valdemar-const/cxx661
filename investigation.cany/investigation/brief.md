# Brief

**Question:** Improve agent feedback in the command layer, Lua and MCP shim of j661. An agent must understand from every answer what happened. It must find the next action itself.

The work list: atomic script history with rollback, same error fields for Lua errors, warnings for wrong arguments, correct screenshot rect/scale, colours/fonts/line styles by name, data key types in describe, working examples, instruction counter, main-thread timeout safety.

**Purpose:** The person's agent worked through the MCP shim and got answers it could not act on. Examples: history_entry null after a failed script, instructions always 0, empty screenshots of a rect, silent argument mistakes, examples that fail.

**Targets:**
- app/projects/lib/arinc661-editor-core (commands, history, suggest, builtin_commands/widgets/help)
- app/projects/lib/arinc661-script (ScriptRuntime: callOnMain/onMain, instruction counter)
- app/projects/lib/arinc661-rpc (api.cpp: eval_script keep_changes, screenshot rect/scale, warnings)
- app/projects/lib/arinc661-ui-wx (screenshot provider, J661_SMOKE=feedback)
- app/README.md and app/tools/mcp-shim/mcp_shim.py

**Constraints:**
- Only write inside app/; nothing inside ~/toolchains/j661fx is opened, read or run (clean room)
- Repository hooks check Russian text in new lines (spelling, jargon, UTR): short sentences, active voice, no participles; README, plan and handoff included
- Command layer free of wxWidgets and Lua; scripts never touch the GUI; Cargo bridge keeps building; every executable keeps --screenshot

**Done when:**
- ctest covers atomic rollback (both modes), Lua error hints, warnings, screenshot rect+scale, colours by name and timeout
- J661_SMOKE=feedback reports 'smoke: feedback ok'
- README has 'Ответы и подсказки' with error examples
- every example runs on sampleFiles/ARINC_WidgetSet1.xml and df.new
- cargo build and rebuild_check pass
