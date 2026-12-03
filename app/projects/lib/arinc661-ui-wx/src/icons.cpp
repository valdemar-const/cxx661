#include "arinc661/wx/icons.h"

#include <map>
#include <string>
#include <utility>

#include <wx/settings.h>

#include "arinc661/wx/theme.h"

namespace arinc661::wxui::icons {

namespace {

/// Shapes of every icon (24x24 box, stroke inherited from the group).
const struct {
    const char* body;
} kBodies[] = {
    // fileNew
    {"<path d='M14 2H7a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V7z'/><path d='M14 2v5h5'/>"
     "<path d='M12 11v6M9 14h6'/>"},
    // fileOpen
    {"<path d='M3 6a1 1 0 0 1 1-1h5l2 2h9a1 1 0 0 1 1 1v2'/>"
     "<path d='M4 20h15a1 1 0 0 0 .95-.68L22 12H7.5a1 1 0 0 0-.95.68L4 20z'/>"},
    // fileSave
    {"<rect x='4' y='3' width='16' height='18' rx='2'/><path d='M8 3v5h7V3'/><path d='M8 21v-7h8v7'/>"},
    // fileSaveAs
    {"<path d='M19 12V7l-4-4H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h4'/><path d='M8 3v5h7V3'/>"
     "<path d='M14 20l1-4 6-6 3 3-6 6-4 1z'/>"},
    // document
    {"<path d='M14 2H7a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V7z'/><path d='M14 2v5h5'/>"
     "<path d='M9 13h6M9 17h4'/>"},
    // snapshot
    {"<path d='M4 8h3l2-3h6l2 3h3a1 1 0 0 1 1 1v10a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V9a1 1 0 0 1 1-1z'/>"
     "<circle cx='12' cy='13.5' r='3.5'/>"},
    // close
    {"<path d='M6 6l12 12M18 6L6 18'/>"},
    // undo
    {"<path d='M9 14L4 9l5-5'/><path d='M4 9h10a6 6 0 0 1 0 12h-3'/>"},
    // redo
    {"<path d='M15 14l5-5-5-5'/><path d='M20 9H10a6 6 0 0 0 0 12h3'/>"},
    // trash
    {"<path d='M4 7h16'/><path d='M10 11v6M14 11v6'/><path d='M6 7l1 13a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1l1-13'/>"
     "<path d='M9 7V4h6v3'/>"},
    // plus
    {"<path d='M12 5v14M5 12h14'/>"},
    // minus
    {"<path d='M5 12h14'/>"},
    // erase
    {"<path d='M16 3l5 5-11 11H5v-5z'/><path d='M13 6l5 5'/><path d='M9 21h12'/>"},
    // search
    {"<circle cx='11' cy='11' r='7'/><path d='M20 20l-4-4'/>"},
    // filter
    {"<path d='M3 5h18l-7 8v6l-4 2v-8z'/>"},
    // zoomIn
    {"<circle cx='11' cy='11' r='7'/><path d='M20 20l-4-4'/><path d='M11 8v6M8 11h6'/>"},
    // zoomOut
    {"<circle cx='11' cy='11' r='7'/><path d='M20 20l-4-4'/><path d='M8 11h6'/>"},
    // zoomFit
    {"<path d='M4 9V5a1 1 0 0 1 1-1h4M15 4h4a1 1 0 0 1 1 1v4M20 15v4a1 1 0 0 1-1 1h-4M9 20H5a1 1 0 0 1-1-1v-4'/>"
     "<rect x='9' y='9' width='6' height='6' rx='1'/>"},
    // grid
    {"<path d='M4 4h16v16H4z'/><path d='M4 9.33h16M4 14.67h16M9.33 4v16M14.67 4v16'/>"},
    // snap
    {"<path d='M5 4v7a7 7 0 0 0 14 0V4h-4v7a3 3 0 0 1-6 0V4z'/><path d='M5 8h4M15 8h4'/>"},
    // visible
    {"<path d='M2 12s3.5-6 10-6 10 6 10 6-3.5 6-10 6S2 12 2 12z'/><circle cx='12' cy='12' r='3'/>"},
    // refresh
    {"<path d='M20 11a8 8 0 1 0-2.3 6.3'/><path d='M20 4v7h-7'/>"},
    // layers
    {"<path d='M12 2l10 5-10 5L2 7z'/><path d='M2 12l10 5 10-5'/><path d='M2 17l10 5 10-5'/>"},
    // widgets
    {"<rect x='3' y='5' width='18' height='14' rx='1'/><path d='M3 9h18'/><rect x='6' y='12.5' width='6' height='4' rx='.5'/>"
     "<path d='M15 13h3M15 16h3'/>"},
    // container
    {"<rect x='3' y='3' width='18' height='18' rx='2'/><rect x='7' y='7' width='10' height='10' rx='1'/>"},
    // interactive
    {"<rect x='3' y='8' width='18' height='8' rx='2'/><path d='M10 12h4'/>"},
    // graphic
    {"<circle cx='8' cy='8' r='4'/><path d='M14 20l3-8 4 8z'/>"},
    // map
    {"<path d='M3 6l6-2 6 2 6-2v14l-6 2-6-2-6 2z'/><path d='M9 4v14M15 6v14'/>"},
    // properties
    {"<path d='M8 6h13M8 12h13M8 18h13'/><path d='M3.5 6h.01M3.5 12h.01M3.5 18h.01'/>"},
    // console
    {"<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M7 9l3 3-3 3M13 15h4'/>"},
    // settings
    {"<path d='M4 7h9M17 7h3M4 12h3M11 12h9M4 17h11M19 17h1'/><circle cx='15' cy='7' r='2'/><circle cx='9' cy='12' r='2'/>"
     "<circle cx='17' cy='17' r='2'/>"},
    // display
    {"<rect x='3' y='4' width='18' height='13' rx='2'/><path d='M8 21h8M12 17v4'/>"},
    // play (filled with the accent colour: see make())
    {"<path d='M7 4l13 8-13 8z'/>"},
    // stop
    {"<rect x='6' y='6' width='12' height='12' rx='1'/>"},
    // connect (plug)
    {"<path d='M9 2v6M15 2v6'/><path d='M6 8h12v3a6 6 0 0 1-6 6 6 6 0 0 1-6-6z'/><path d='M12 17v5'/>"},
    // disconnect
    {"<path d='M9 2v6M15 2v6'/><path d='M6 8h12v3a6 6 0 0 1-6 6 6 6 0 0 1-6-6z'/><path d='M12 17v5'/><path d='M3 3l18 18'/>"},
    // send
    {"<path d='M22 2L11 13'/><path d='M22 2l-7 20-4-9-9-4z'/>"},
    // server
    {"<rect x='3' y='3' width='18' height='7' rx='1.5'/><rect x='3' y='14' width='18' height='7' rx='1.5'/>"
     "<path d='M7 6.5h.01M7 17.5h.01'/>"},
    // client
    {"<rect x='3' y='3' width='18' height='12' rx='2'/><path d='M8 21h8M12 15v6'/>"},
    // saveFile
    {"<path d='M12 3v12M7 10l5 5 5-5'/><path d='M4 20h16'/>"},
    // info (stroke: info colour)
    {"<circle cx='12' cy='12' r='9'/><path d='M12 11v5M12 8h.01'/>"},
    // warning (stroke: warning colour)
    {"<path d='M12 3l10 18H2z'/><path d='M12 10v4M12 17h.01'/>"},
    // error (stroke: error colour)
    {"<circle cx='12' cy='12' r='9'/><path d='M12 7v6M12 16h.01'/>"},
    // debug
    {"<path d='M8 9l-4 3 4 3M16 9l4 3-4 3'/>"},
    // ok (stroke: success colour)
    {"<circle cx='12' cy='12' r='9'/><path d='M8 12l3 3 5-6'/>"},
};

enum class Icon { fileNew, fileOpen, fileSave, fileSaveAs, document, snapshot, close, undo, redo, trash, plus, minus, erase,
                  search, filter, zoomIn, zoomOut, zoomFit, grid, snap, visible, refresh, layers, widgets, container,
                  interactive, graphic, map, properties, console, settings, display, play, stop, connect, disconnect, send,
                  server, client, saveFile, info, warning, error, debug, ok };

/// Filled icons use the fill colour instead of the stroke colour.
bool isFilled(Icon icon)
{
    return icon == Icon::play || icon == Icon::stop;
}

/// Semantic colours of the level icons; empty = the text colour of the theme.
const char* fixedColour(Icon icon)
{
    switch (icon) {
    case Icon::play:
    case Icon::ok: return "success";
    case Icon::stop:
    case Icon::error: return "error";
    case Icon::warning: return "warning";
    case Icon::info: return "info";
    default: return "";
    }
}

wxString colourFor(const char* semantic)
{
    const std::string name(semantic);
    if (name == "success") return theme::success().GetAsString(wxC2S_HTML_SYNTAX);
    if (name == "error") return theme::error().GetAsString(wxC2S_HTML_SYNTAX);
    if (name == "warning") return theme::warning().GetAsString(wxC2S_HTML_SYNTAX);
    if (name == "info") return theme::info().GetAsString(wxC2S_HTML_SYNTAX);
    return theme::text().GetAsString(wxC2S_HTML_SYNTAX);
}

/// Bundles per (icon, colour): rasterized once, reused by every window.
using CacheKey = std::pair<int, std::string>;
std::map<CacheKey, wxBitmapBundle>& cache()
{
    static std::map<CacheKey, wxBitmapBundle> instance;
    return instance;
}

wxBitmapBundle make(Icon icon, const wxString& colour = {})
{
    const auto index = static_cast<std::size_t>(icon);
    const wxString stroke = colour.empty() ? colourFor(fixedColour(icon)) : colour;
    const CacheKey key(static_cast<int>(index), stroke.ToStdString());
    auto& store = cache();
    if (auto it = store.find(key); it != store.end()) return it->second;
    const bool filled = isFilled(icon);
    const wxString svg = wxString::Format(
        "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'>"
        "<g fill='%s' stroke='%s' stroke-width='1.75' stroke-linecap='round' stroke-linejoin='round'>%s</g></svg>",
        filled ? stroke : wxString("none"), stroke, wxString::FromUTF8(kBodies[index].body));
    char* buffer = new char[svg.length() + 1];
    strcpy(buffer, svg.utf8_str().data());
    wxBitmapBundle bundle = wxBitmapBundle::FromSVG(buffer, wxSize(24, 24));
    delete[] buffer;
    store.emplace(key, bundle);
    return bundle;
}

} // namespace

wxBitmapBundle fromSvg(const char* body, const wxString& stroke, const wxSize& size)
{
    const wxString svg = wxString::Format(
        "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'>"
        "<g fill='none' stroke='%s' stroke-width='1.75' stroke-linecap='round' stroke-linejoin='round'>%s</g></svg>",
        stroke, wxString::FromUTF8(body));
    char* buffer = new char[svg.length() + 1];
    strcpy(buffer, svg.utf8_str().data());
    wxBitmapBundle bundle = wxBitmapBundle::FromSVG(buffer, size);
    delete[] buffer;
    return bundle;
}

#define CXX661_DEFINE_ICON(fn, constant)                                                                                \
    wxBitmapBundle fn() { return make(Icon::constant); }                                                              \
    wxBitmapBundle fn(const wxString& colour) { return make(Icon::constant, colour); }

CXX661_DEFINE_ICON(fileNew, fileNew)
CXX661_DEFINE_ICON(fileOpen, fileOpen)
CXX661_DEFINE_ICON(fileSave, fileSave)
CXX661_DEFINE_ICON(fileSaveAs, fileSaveAs)
CXX661_DEFINE_ICON(document, document)
CXX661_DEFINE_ICON(snapshot, snapshot)
CXX661_DEFINE_ICON(close, close)
CXX661_DEFINE_ICON(undo, undo)
CXX661_DEFINE_ICON(redo, redo)
CXX661_DEFINE_ICON(trash, trash)
CXX661_DEFINE_ICON(plus, plus)
CXX661_DEFINE_ICON(minus, minus)
CXX661_DEFINE_ICON(erase, erase)
CXX661_DEFINE_ICON(search, search)
CXX661_DEFINE_ICON(filter, filter)
CXX661_DEFINE_ICON(zoomIn, zoomIn)
CXX661_DEFINE_ICON(zoomOut, zoomOut)
CXX661_DEFINE_ICON(zoomFit, zoomFit)
CXX661_DEFINE_ICON(grid, grid)
CXX661_DEFINE_ICON(snap, snap)
CXX661_DEFINE_ICON(visible, visible)
CXX661_DEFINE_ICON(refresh, refresh)
CXX661_DEFINE_ICON(layers, layers)
CXX661_DEFINE_ICON(widgets, widgets)
CXX661_DEFINE_ICON(container, container)
CXX661_DEFINE_ICON(interactive, interactive)
CXX661_DEFINE_ICON(graphic, graphic)
CXX661_DEFINE_ICON(map, map)
CXX661_DEFINE_ICON(properties, properties)
CXX661_DEFINE_ICON(console, console)
CXX661_DEFINE_ICON(settings, settings)
CXX661_DEFINE_ICON(display, display)
CXX661_DEFINE_ICON(play, play)
CXX661_DEFINE_ICON(stop, stop)
CXX661_DEFINE_ICON(connect, connect)
CXX661_DEFINE_ICON(disconnect, disconnect)
CXX661_DEFINE_ICON(send, send)
CXX661_DEFINE_ICON(server, server)
CXX661_DEFINE_ICON(client, client)
CXX661_DEFINE_ICON(saveFile, saveFile)
CXX661_DEFINE_ICON(info, info)
CXX661_DEFINE_ICON(warning, warning)
CXX661_DEFINE_ICON(error, error)
CXX661_DEFINE_ICON(debug, debug)
CXX661_DEFINE_ICON(ok, ok)

#undef CXX661_DEFINE_ICON

} // namespace arinc661::wxui::icons
