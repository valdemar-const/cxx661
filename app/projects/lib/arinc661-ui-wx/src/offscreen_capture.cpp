// Off-screen pictures of the windows for the screenshot option: the widgets
// are drawn by the platform itself into an image, so the picture does not
// depend on what the display shows (a locked session, a window covered by
// another one ...). The OpenGL canvases are rendered separately by the
// canvas (see LayerCanvas::captureImage) and pasted over the picture.
#include "arinc661/wx/app_support.h"

#include <cstdio>

#include <wx/dcmemory.h>
#include <wx/image.h>

#if defined(__WXGTK__)
#include <gtk/gtk.h>
#include <cairo.h>
#endif

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace arinc661::wxui {

/// Rectangle of the native window on the display (decorations included where the platform has them).
wxRect nativeWindowRect(wxWindow* window)
{
#if defined(__WXGTK__)
    GtkWidget* widget = static_cast<GtkWidget*>(window->GetHandle());
    if (widget == nullptr) return wxRect(window->ClientToScreen(wxPoint(0, 0)), window->GetClientSize());
    GtkAllocation allocation;
    gtk_widget_get_allocation(widget, &allocation);
    int x = 0;
    int y = 0;
    if (GdkWindow* gdk = gtk_widget_get_window(widget); gdk != nullptr) {
        gdk_window_get_origin(gdk, &x, &y);
    }
    return wxRect(x, y, allocation.width, allocation.height);
#elif defined(__WXMSW__)
    RECT rect{};
    if (const HWND hwnd = window->GetHWND(); hwnd != nullptr && ::GetWindowRect(hwnd, &rect)) {
        return wxRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    }
    return wxRect(window->ClientToScreen(wxPoint(0, 0)), window->GetClientSize());
#else
    return wxRect(window->ClientToScreen(wxPoint(0, 0)), window->GetClientSize());
#endif
}

wxImage renderWindowOffScreen(wxWindow* window)
{
#if defined(__WXGTK__)
    GtkWidget* widget = static_cast<GtkWidget*>(window->GetHandle());
    if (widget == nullptr || !gtk_widget_get_realized(widget)) return {};
    GtkAllocation allocation;
    gtk_widget_get_allocation(widget, &allocation);
    const int width = allocation.width;
    const int height = allocation.height;
    if (width <= 0 || height <= 0) return {};
    // GTK 3 draws every widget (and its children) through a cairo context
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    cairo_t* cr = cairo_create(surface);
    gtk_widget_draw(widget, cr);
    cairo_destroy(cr);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return {};
    }
    const unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    wxImage image(width, height, false);
    unsigned char* rgb = image.GetData();
    // RGB24 pixels are 32-bit words (blue, green, red, unused in memory)
    for (int y = 0; y < height; ++y) {
        const unsigned char* src = data + static_cast<std::ptrdiff_t>(y) * stride;
        unsigned char* dst = rgb + static_cast<std::ptrdiff_t>(y) * width * 3;
        for (int x = 0; x < width; ++x) {
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            src += 4;
            dst += 3;
        }
    }
    cairo_surface_destroy(surface);
    return image;
#elif defined(__WXMSW__)
    const HWND hwnd = window->GetHWND();
    if (hwnd == nullptr) return {};
    RECT rect{};
    if (!::GetWindowRect(hwnd, &rect)) return {};
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) return {};
    wxBitmap bitmap(width, height, 32);
    wxMemoryDC memory(bitmap);
    // PW_RENDERFULLCONTENT also gets the parts drawn through DirectX (covered windows included)
    if (!::PrintWindow(hwnd, memory.GetHDC(), PW_RENDERFULLCONTENT)) return {};
    wxImage image = bitmap.ConvertToImage();
    if (image.HasAlpha()) image.ClearAlpha();
    return image;
#else
    wxUnusedVar(window);
    return {};
#endif
}

#if defined(__WXGTK__)
/// One line of the widget tree dump: state, allocation and window of a widget.
void dumpGtkWidget(GtkWidget* widget, int depth, std::string& out)
{
    GtkAllocation a;
    gtk_widget_get_allocation(widget, &a);
    char line[512];
    std::snprintf(line, sizeof(line), "%*s%s vis=%d map=%d nowin=%d alloc=%d,%d %dx%d", depth * 2, "",
                  G_OBJECT_TYPE_NAME(widget), gtk_widget_get_visible(widget) ? 1 : 0, gtk_widget_get_mapped(widget) ? 1 : 0,
                  gtk_widget_get_has_window(widget) ? 0 : 1, a.x, a.y, a.width, a.height);
    out += line;
    if (GdkWindow* gdk = gtk_widget_get_window(widget); gdk != nullptr && gtk_widget_get_has_window(widget)) {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        gdk_window_get_position(gdk, &x, &y);
        w = gdk_window_get_width(gdk);
        h = gdk_window_get_height(gdk);
        std::snprintf(line, sizeof(line), " win=%p viewable=%d pos=%d,%d %dx%d", static_cast<void*>(gdk),
                      gdk_window_is_viewable(gdk) ? 1 : 0, x, y, w, h);
        out += line;
    }
    out += '\n';
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* it = children; it != nullptr; it = it->next) dumpGtkWidget(GTK_WIDGET(it->data), depth + 1, out);
        g_list_free(children);
    }
}

/// wx side of the dump: class, shown flags and rectangle of every window.
void dumpWxWindow(wxWindow* window, int depth, std::string& out)
{
    GtkWidget* widget = static_cast<GtkWidget*>(window->GetHandle());
    const wxRect r = window->GetRect();
    const wxSize best = window->GetBestSize();
    char line[512];
    std::snprintf(line, sizeof(line), "%*s%s gtk=%s vis=%d map=%d shown=%d onscreen=%d rect=%d,%d %dx%d best=%dx%d\n", depth * 2, "",
                  window->GetClassInfo()->GetClassName(), widget != nullptr ? G_OBJECT_TYPE_NAME(widget) : "-",
                  widget != nullptr && gtk_widget_get_visible(widget) ? 1 : 0, widget != nullptr && gtk_widget_get_mapped(widget) ? 1 : 0,
                  window->IsShown() ? 1 : 0, window->IsShownOnScreen() ? 1 : 0, r.x, r.y, r.width, r.height, best.x, best.y);
    out += line;
    for (wxWindow* child : window->GetChildren()) dumpWxWindow(child, depth + 1, out);
}
#endif

std::string dumpWidgetTree(wxWindow* window)
{
    std::string out;
#if defined(__WXGTK__)
    if (GtkWidget* widget = static_cast<GtkWidget*>(window->GetHandle()); widget != nullptr) {
        dumpGtkWidget(widget, 0, out);
    }
    out += "--- wx windows ---\n";
    dumpWxWindow(window, 0, out);
#else
    wxUnusedVar(window);
#endif
    return out;
}

} // namespace arinc661::wxui
