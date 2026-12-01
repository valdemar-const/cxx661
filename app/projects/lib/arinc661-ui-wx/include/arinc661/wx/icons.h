// The icon set of the toolkit: original line icons embedded as SVG and
// rasterized by wxWidgets at the scale of the display (HiDPI ready). The
// stroke follows the text colour of the desktop theme, so the icons stay
// visible in light and dark themes; a few semantic colours (accent, error,
// success) are shared with theme.h.
#pragma once

#include <wx/bmpbndl.h>

#include "arinc661/wx/export.h"

namespace arinc661::wxui::icons {

/// Line icon in the text colour of the theme.
#define J661_ICON(name)                                                                                               \
    ARINC661_UI_WX_API wxBitmapBundle name();                                                                         \
    /** Same icon with an explicit stroke colour ("#rrggbb"). */                                                     \
    ARINC661_UI_WX_API wxBitmapBundle name(const wxString& colour);

// files
J661_ICON(fileNew)
J661_ICON(fileOpen)
J661_ICON(fileSave)
J661_ICON(fileSaveAs)
J661_ICON(document)
J661_ICON(snapshot)
J661_ICON(close)
// editing
J661_ICON(undo)
J661_ICON(redo)
J661_ICON(trash)
J661_ICON(plus)
J661_ICON(minus)
J661_ICON(erase)
J661_ICON(search)
J661_ICON(filter)
// view
J661_ICON(zoomIn)
J661_ICON(zoomOut)
J661_ICON(zoomFit)
J661_ICON(grid)
J661_ICON(snap)
J661_ICON(visible)
J661_ICON(refresh)
// panels
J661_ICON(layers)
J661_ICON(widgets)
J661_ICON(container)
J661_ICON(interactive)
J661_ICON(graphic)
J661_ICON(map)
J661_ICON(properties)
J661_ICON(console)
J661_ICON(settings)
J661_ICON(display)
// runtime
J661_ICON(play)
J661_ICON(stop)
J661_ICON(connect)
J661_ICON(disconnect)
J661_ICON(send)
J661_ICON(server)
J661_ICON(client)
J661_ICON(saveFile)
// levels
J661_ICON(info)
J661_ICON(warning)
J661_ICON(error)
J661_ICON(debug)
J661_ICON(ok)

#undef J661_ICON

/// Rasterizes an SVG icon with the given stroke colour; `body` holds the
/// shapes of a 24x24 icon. Public for the panes that need their own glyphs.
ARINC661_UI_WX_API wxBitmapBundle fromSvg(const char* body, const wxString& stroke, const wxSize& size = wxSize(24, 24));

} // namespace arinc661::wxui::icons
