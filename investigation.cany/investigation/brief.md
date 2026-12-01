# Brief

**Question:** The person does not see the preview of the Definition File they create in the editor: find why the centre of the editor window (tabs and canvas) stays blank and fix it.

**Purpose:** After the wxAUI refresh the editor lost its DF preview on the person's machine (second launch onwards); the screenshot checks never showed it because they draw the window off screen and skip the saved layout.

**Targets:**
- app/projects/lib/arinc661-ui-wx (AuiFrame layout restore, editor/client centre panes)
- ~/.config/j661.conf (saved layouts of the person, read-only evidence)
- wxWidgets 3.3.4 framemanager.cpp (LoadPerspective, SafeSet)

**Constraints:**
- Only write inside app/; the person's ~/.config/j661.conf is read-only evidence (copies under a temporary XDG_CONFIG_HOME were used for the tests)
- Keep wxWidgets 3.3.4 + wxAUI; no change to the business logic
- Every executable keeps --screenshot; the Cargo bridge keeps building
- Interactive checks must not disturb the person: short runs, killed afterwards

**Done when:** On the real screen (not only off screen) the editor shows the Welcome page and, after New Definition File, the layer canvas; this survives exit and restart with a saved layout, also with the layouts saved by the previous build; the client and the server show their centre panes too; J661_SMOKE=layout reports the round trip, a layout without the centre entry and the reset as shown.
