# Hypotheses

## hyp_1 (Supported)

The editor's DF preview is blank on the person's machine because the centre pane (the wxAuiNotebook) had an auto-generated random name; wxAuiManager::LoadPerspective first hides every pane and only re-shows those it finds by name in the saved layout, so from the second launch on the centre pane (and the client's element panel) stayed hidden. The --screenshot checks never saw it: they draw the window off screen and skip the saved layout.

Prediction: With the person's saved ~/.config/j661.conf the GTK widget tree shows the notebook vis=0 map=0 alloc=-1,-1 and the pane shown=0; with an empty config the same pane is shown=1; after naming the pane and guarding unknown panes the preview appears on the real screen with the stale config too.

- Observed 2026-12-01: dump of the GTK tree of the running editor (J661_GTK_DUMP) with the person's config: notebook wxPizza vis=0 map=0 alloc=-1,-1 1x1, pane shown=0 state=16642 (optionHidden); gdb: wxAuiManager::LoadPerspective called from AuiFrame::restorePerspective; with XDG_CONFIG_HOME on an empty dir: pane shown=1 rect=325,36 590x539. wxWidgets 3.3.4 framemanager.cpp LoadPerspective: 'p.Hide()' for all panes then SafeSet for the named ones; SafeSet also drops pane.icon. Fixed: addCentrePane(name) ('documents' editor, 'element' client), applyPerspective keeps the visibility of panes absent from the saved string and re-applies the caption icons, Reset layout applies at once. Verified on the real screen (ffmpeg x11grab + XTest clicks): Welcome page, New DF -> layer canvas, New widget -> panel drawn, exit -> restart with the saved layout; client and server centre panes too; J661_SMOKE=layout reports round trip=true, without an entry=true, after a reset=true.
