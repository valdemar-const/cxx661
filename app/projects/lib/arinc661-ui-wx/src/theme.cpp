#include "arinc661/wx/theme.h"

#include <wx/settings.h>
#include <wx/settings.h>

namespace arinc661::wxui::theme {

namespace {

double luminance(const wxColour& colour)
{
    return 0.2126 * colour.Red() + 0.7152 * colour.Green() + 0.0722 * colour.Blue();
}

} // namespace

wxColour text()
{
    return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
}

wxColour muted()
{
    // halfway between the text and the window colour: readable, secondary
    const wxColour base = text();
    const wxColour bg = window();
    return wxColour((base.Red() * 3 + bg.Red()) / 4, (base.Green() * 3 + bg.Green()) / 4,
                    (base.Blue() * 3 + bg.Blue()) / 4);
}

wxColour window()
{
    return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
}

wxColour accent()
{
    return wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
}

wxColour error()
{
    return isDark() ? wxColour(0xef, 0x53, 0x53) : wxColour(0xc6, 0x28, 0x28);
}

wxColour warning()
{
    return isDark() ? wxColour(0xff, 0xb7, 0x4c) : wxColour(0xb2, 0x6a, 0x00);
}

wxColour success()
{
    return isDark() ? wxColour(0x57, 0xd9, 0xa3) : wxColour(0x1b, 0x7f, 0x3a);
}

wxColour info()
{
    return isDark() ? wxColour(0x64, 0xb5, 0xf6) : wxColour(0x15, 0x65, 0xc0);
}

bool isDark()
{
    return luminance(window()) < 128.0;
}

wxFont monospace(int pointSizeDelta)
{
    wxFont font = wxSystemSettings::GetFont(wxSYS_SYSTEM_FONT);
    font.SetFamily(wxFONTFAMILY_TELETYPE);
    font.SetPointSize(std::max(font.GetPointSize() + pointSizeDelta, 7));
    return font;
}

wxFont smallFont()
{
    wxFont font = wxSystemSettings::GetFont(wxSYS_SYSTEM_FONT);
    font.SetPointSize(std::max(font.GetPointSize() - 1, 7));
    return font;
}

} // namespace arinc661::wxui::theme
