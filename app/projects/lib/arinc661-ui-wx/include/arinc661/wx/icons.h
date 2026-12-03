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
#define CXX661_ICON(name)                                                                                               \
    ARINC661_UI_WX_API wxBitmapBundle name();                                                                         \
    /** Same icon with an explicit stroke colour ("#rrggbb"). */                                                     \
    ARINC661_UI_WX_API wxBitmapBundle name(const wxString& colour);

// files
CXX661_ICON(fileNew)
CXX661_ICON(fileOpen)
CXX661_ICON(fileSave)
CXX661_ICON(fileSaveAs)
CXX661_ICON(document)
CXX661_ICON(snapshot)
CXX661_ICON(close)
// editing
CXX661_ICON(undo)
CXX661_ICON(redo)
CXX661_ICON(trash)
CXX661_ICON(plus)
CXX661_ICON(minus)
CXX661_ICON(erase)
CXX661_ICON(search)
CXX661_ICON(filter)
// view
CXX661_ICON(zoomIn)
CXX661_ICON(zoomOut)
CXX661_ICON(zoomFit)
CXX661_ICON(grid)
CXX661_ICON(snap)
CXX661_ICON(visible)
CXX661_ICON(refresh)
// panels
CXX661_ICON(layers)
CXX661_ICON(widgets)
CXX661_ICON(container)
CXX661_ICON(interactive)
CXX661_ICON(graphic)
CXX661_ICON(map)
CXX661_ICON(properties)
CXX661_ICON(console)
CXX661_ICON(settings)
CXX661_ICON(display)
// runtime
CXX661_ICON(play)
CXX661_ICON(stop)
CXX661_ICON(connect)
CXX661_ICON(disconnect)
CXX661_ICON(send)
CXX661_ICON(server)
CXX661_ICON(client)
CXX661_ICON(saveFile)
// levels
CXX661_ICON(info)
CXX661_ICON(warning)
CXX661_ICON(error)
CXX661_ICON(debug)
CXX661_ICON(ok)

#undef CXX661_ICON

/// Rasterizes an SVG icon with the given stroke colour; `body` holds the
/// shapes of a 24x24 icon. Public for the panes that need their own glyphs.
ARINC661_UI_WX_API wxBitmapBundle fromSvg(const char* body, const wxString& stroke, const wxSize& size = wxSize(24, 24));

} // namespace arinc661::wxui::icons
