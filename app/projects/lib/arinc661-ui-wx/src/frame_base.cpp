#include "arinc661/wx/frames.h"

#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/menu.h>

#include "arinc661/core/logging.h"

namespace arinc661::wxui {

FrameBase::FrameBase(const StartupOptions& startup) : startup_(startup) {}

FrameBase::~FrameBase() = default;

bool FrameBase::createWindow(const wxString& title, const wxSize& size)
{
    return wxFrame::Create(nullptr, wxID_ANY, title, wxDefaultPosition, size);
}

bool FrameBase::show()
{
    if (startup_.screenshotMode()) {
        // keep drawing while the window is not focused: the check needs its frames
        canvas_->setContinuousRepaint(true);
        canvas_->setAnimation(60);
        canvas_->onFrame = [this](std::uint64_t frame) { takeScreenshot(frame); };
    }
    Show();
    if (startup_.screenshotMode()) {
        lowerBehindOthers(this);
        // The widget panels are read from the screen for the picture: put the
        // window in front (without giving it the focus) for the short capture.
        Raise();
    }
    return true;
}

/// Picture of the client area of the window: the widgets are read from the
/// screen, the OpenGL canvas from its back buffer (screen reads of GL areas
/// are unreliable); both are composed into one image.
static wxImage captureWindow(wxFrame* frame, LayerCanvas* canvas)
{
    wxImage picture;
    const wxSize size = frame->GetClientSize();
    if (size.GetWidth() <= 0 || size.GetHeight() <= 0) return picture;
    const wxPoint origin = frame->ClientToScreen(wxPoint(0, 0));
    wxBitmap bitmap(size.GetWidth(), size.GetHeight(), 32);
    wxMemoryDC memory(bitmap);
    wxScreenDC screen;
    memory.Blit(0, 0, size.GetWidth(), size.GetHeight(), &screen, origin.x, origin.y);
    picture = bitmap.ConvertToImage();
    if (picture.HasAlpha()) picture.ClearAlpha();
    if (canvas != nullptr) {
        const wxImage gl = canvas->captureImage();
        if (gl.IsOk()) {
            const wxPoint position = canvas->GetPosition(); // relative to its parent panel
            wxPoint inFrame = frame->ScreenToClient(canvas->ClientToScreen(wxPoint(0, 0)));
            wxUnusedVar(position);
            picture.Paste(gl, std::max(inFrame.x, 0), std::max(inFrame.y, 0));
        }
    }
    return picture;
}

bool FrameBase::saveWindowPicture(const std::filesystem::path& file)
{
    wxImage picture = captureWindow(this, canvas_);
    if (!picture.IsOk() && canvas_ != nullptr) picture = canvas_->captureImage();
    bool ok = false;
    if (picture.IsOk()) {
        std::error_code ec;
        if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
        ok = picture.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG);
    }
    log::get("j661.server")->info("screenshot {}: {}", ok ? "saved" : "FAILED", file.string());
    return ok;
}

void FrameBase::takeScreenshot(std::uint64_t frame)
{
    if (screenshotDone_ || frame < static_cast<std::uint64_t>(startup_.screenshotFrames)) {
        return;
    }
    screenshotDone_ = true;
    saveWindowPicture(startup_.screenshot);
    CallAfter([this] { Close(true); });
}

void FrameBase::onAbout(wxCommandEvent&)
{
    showAbout(this, GetTitle().ToStdString());
}

} // namespace arinc661::wxui
