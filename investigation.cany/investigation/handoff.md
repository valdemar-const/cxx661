# Handoff

DONE (turn 7, 2026-12-01 ~21:20 MSK): request #304 (better agent feedback in the command layer, Lua and MCP shim) is finished and committed. The commit is 2eba22b. Hooks passed after README fixes: 4 long sentences, 4 grammar notes, 17 UTR/spell findings.

The previous builder (paused at #310) had implemented items 1-9. This turn verified them live. The probe editor ran off screen on port 8699 via J661_SETTINGS. The turn also closed the gaps found:

(a) The feedback smoke now checks the CONTENT of the rect screenshot. It counts 54614 dark pixels of the button label on the layer background. It saves shots/feedback-rect.png next to the window screenshot.

(b) smokeRpc uses runSmoke and smokeLayout prints to stdout too. All three smokes are readable headless.

(c) Graphics table examples and next pointed at widget 1. That widget is the panel: no ColorIndex, Font or LineStyleIndex. Now tableUseExample() picks a widget of the shown layer with the parameter (label 55 for fonts). Without such a widget it picks a new A661_GP_RECTANGLE, A661_LABEL or A661_GP_LINE. line_styles has no DF parameter in the catalogue, so describe says 'read only' and offers graphics.line_styles{name=...}.

(d) 'у виджета X нет параметра' (param.set/get, widget.add params, describe) now names the types that have it. It puts a representative graphic primitive first (paramTypes()) and gives a working call. No next points back to the dead end.

(e) describe('StyleSet'/'PosX'/'ColorIndex') describes a parameter without a widget type (ParamAny: data.widgets, widget_count).

(f) tools/check_examples.py also runs hello().data.start on the sample and on a new DF.

Tests: editor-core 37, script 26, rpc 12, core 16, net 2 (ctest 5/5).

Live-verified through JSON-RPC: all hello start calls, README examples, table examples, MCP shim (initialize instructions, tools/list, eval_script errors with hint/suggest/warnings, screenshot image). Verified only programmatically, no real mouse: everything in the GUI panels.

Traps:
- The Read tool's preview of big PNGs shows a 'TEXT' box that is not in the file. Crop to check.
- Documents accumulate in the session: df.new never closes the previous DF. This is by design and safe for unsaved changes.
- registry.execute takes a command NAME, not a Lua call.
- CommandResult::success copies the value. Set r.value after it, not the local `out`.
- The hook blocks on ANY finding in added lines, warnings included.

Open: Look and Feel styles (unk_300a9a920a238204), unchanged.

Ideas for next:
- Close-document policy for agents (df.new accumulates tabs).
- A 'wizard' next chain for building a DF from scratch.
- LineStyleIndex in the catalogue if the standard has it.
