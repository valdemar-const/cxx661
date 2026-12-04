# Brief

**Question:** The person clarifies the report of the editor: in their scenario the width and height of a PUSH_BUTTON and its x, y coordinates did not apply, and after selecting another element and the button again the property grid showed the old values. Do the geometry rows of a button take an edit typed on the keyboard in the build of 607217e, and does the grid show the new values when the selection returns?

**Purpose:** The person edits the geometry of a new push button (a new Definition File, New widget, then SizeX, SizeY, PosX, PosY in the Properties pane) and needs the canvas and the grid to follow at once; the report may describe the build before 607217e or a defect that is still there.

**Targets:**
- app/projects/lib/arinc661-ui-wx/src/editor_frame.cpp (smokeGrid, activateTab, save, onPropertyEdited)
- app/projects/lib/arinc661-ui-wx/src/panels.cpp (PropertyPanel::showWidget, commitPendingEdit, populatePropertyGrid)
- app/projects/lib/arinc661-editor-core/src/builtin_widgets.cpp (param.set)
- app/README.md
- reference/editor-window.png

**Constraints:**
- Only write inside app/; nothing inside ~/toolchains/j661fx is opened, read or run (clean room)
- The person works at the machine: no pointer or key input goes to the real display; key and click events are fed to the widgets of the editor in process (gtk_main_do_event)
- Repository hooks check Russian text in new lines (spelling, jargon, UTR); README included
- The person's settings file ~/.config/cxx661.conf is read only (screenshot runs never save)
- A header of arinc661-ui-wx costs a 5-minute rebuild: change headers once, then build
- One commit per stage: the fixes of this turn join 607217e through amend (the commit is not pushed)

**Done when:** A self-check feeds real GTK key and click events to the rows of a new push button in a new Definition File (SizeX, SizeY, PosX, PosY with Enter, and one value left without Enter): the model, the grid and the canvas follow; the Panel is selected and the button again: the grid shows the new values; a value left without Enter also survives a switch of the tab and a save; CXX661_SMOKE=grid reports ok, ctest 5/5, the Cargo bridge builds; a fresh screenshot of the editor is compared with reference/editor-window.png.
