// Colours and fonts of the toolkit windows, taken from the desktop theme so
// the programs follow a light or dark GTK/Windows theme, plus a few semantic
// colours (error, warning, success, information) shared by icons, logs and
// status bars.
#pragma once

#include <wx/colour.h>
#include <wx/font.h>

#include "arinc661/wx/export.h"

namespace arinc661::wxui::theme {

/// Text colour of the theme (icons, labels).
ARINC661_UI_WX_API wxColour text();
/// Secondary text (hints, captions of the selected widget).
ARINC661_UI_WX_API wxColour muted();
/// Window background of the theme.
ARINC661_UI_WX_API wxColour window();
/// Accent colour of the theme (selection, primary actions).
ARINC661_UI_WX_API wxColour accent();
ARINC661_UI_WX_API wxColour error();
ARINC661_UI_WX_API wxColour warning();
ARINC661_UI_WX_API wxColour success();
ARINC661_UI_WX_API wxColour info();

/// Whether the desktop theme is dark.
ARINC661_UI_WX_API bool isDark();

/// Monospaced font for logs and identifiers.
ARINC661_UI_WX_API wxFont monospace(int pointSizeDelta = 0);
/// The system UI font, slightly smaller (secondary labels).
ARINC661_UI_WX_API wxFont smallFont();

} // namespace arinc661::wxui::theme
