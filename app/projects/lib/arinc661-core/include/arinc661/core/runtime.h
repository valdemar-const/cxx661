// The CDS runtime: applies the commands of the User Applications to the
// layers/widgets of the definition and produces the notifications the CDS
// sends back. GUI-free and socket-free — transports hand it byte buffers.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/model.h"
#include "arinc661/core/protocol.h"

namespace arinc661 {

struct RuntimeOptions {
    /// Byte order of notifications produced by user interaction (which is not
    /// a reply to a request).
    bool bigEndian{false};
    /// Whether a UA may change parameters of a layer while it is not active
    /// (ARINC 661 says no; the standard behaviour is the default).
    bool strictActivation{true};
};

struct ApplyStats {
    std::size_t blocks{0};  // blocks in the message
    std::size_t applied{0}; // successfully applied
    std::size_t errors{0};  // error reports sent back
};

/// Simulated Cockpit Display System.
class ARINC661_CORE_API CdsRuntime {
public:
    explicit CdsRuntime(CdsDefinition& def, RuntimeOptions options = {});

    /// Applies one UA message and returns the reply (the error reports, if
    /// any) in the endianness of the request. Malformed messages yield an
    /// A661_ERR_INVALID_COMMAND_STRUCTURE / A661_ERR_WRONG_ARINC_ID report.
    std::vector<std::byte> applyMessage(std::span<const std::byte> message);
    ApplyStats applyMessage(std::span<const std::byte> message, std::vector<std::byte>& reply);

    // --- direct API (GUI, tests) -----------------------------------------
    /// Sets a runtime parameter by name. Fails when the parameter is not
    /// runtime-settable or the value has the wrong type.
    bool setParameter(Layer& layer, Widget& widget, std::string_view paramName, const PropValue& value,
                      std::string* error = nullptr);
    bool setParameter(Layer& layer, Widget& widget, ParamId param, const PropValue& value,
                      std::string* error = nullptr);
    bool setLayerVisible(LayerId layer, ContextId context, bool visible);
    bool setLayerActive(LayerId layer, ContextId context, bool active);

    // --- events produced by the display ------------------------------------
    /// Queues a widget event carrying the widget's current value of the parameter.
    void pushWidgetEvent(const Layer& layer, const Widget& widget, std::string_view paramName);
    void pushWidgetEvent(const Layer& layer, const Widget& widget, std::string_view paramName,
                         const PropValue& value);
    void pushLayerEvent(const Layer& layer, std::string_view eventName);
    [[nodiscard]] bool hasNotifications() const { return !notifications_.empty(); }
    /// Hands out all queued notifications as one message (empty when none).
    std::vector<std::byte> takeNotifications();

    // --- user interaction on the display -----------------------------------
    enum class PointerAction { Down, Up, Enter, Leave };
    /// Feeds a pointer event on an interactive widget: buttons press/release,
    /// toggles and check boxes flip, radio buttons switch on, edit boxes commit.
    /// Coordinates are in layer units (used for sliders / scroll bars).
    void handlePointer(Layer& layer, Widget& widget, PointerAction action, double x, double y);
    /// Directly toggles the state widget (toggle button, check box, radio button).
    void toggle(Layer& layer, Widget& widget);
    /// Sets the value of a slider / scroll bar from a pointer position.
    void dragValue(Layer& layer, Widget& widget, double x, double y);
    /// Commits text typed into an edit box (sends A661_VALUE).
    void commitText(Layer& layer, Widget& widget, std::string_view text);
    /// Selects an entry of a combo box (sends SelectedEntry).
    void selectEntry(Layer& layer, Widget& widget, int entry);

    [[nodiscard]] bool isPressed(const Layer& layer, WidgetId widget) const;

    // --- change tracking ---------------------------------------------------
    /// Increased whenever something the renderer draws changed.
    [[nodiscard]] std::uint64_t revision() const { return revision_; }
    /// Called after each visible change (the GUI schedules a repaint).
    std::function<void()> onChanged;
    /// Called after each widget/layer event was queued (the transport sends it).
    std::function<void()> onNotification;

    [[nodiscard]] const CdsDefinition& definition() const { return def_; }
    [[nodiscard]] CdsDefinition& definition() { return def_; }
    [[nodiscard]] const RuntimeOptions& options() const { return options_; }

private:
    void changed();
    void pushLayerAddress(proto::MessageWriter& w, const Layer& layer, const Widget& widget);
    void appendNotification(const std::function<void(proto::MessageWriter&)>& fill);

    CdsDefinition& def_;
    RuntimeOptions options_;
    std::uint64_t revision_{1};
    std::vector<std::byte> notifications_;
    std::set<WidgetId> pressed_; // per layer is implied by unique widget ids
    std::set<LayerId> pressedLayers_;
};

/// Finds the deepest visible widget of the layer under a point (layer units).
/// Containers are returned when no interactive child is hit.
[[nodiscard]] ARINC661_CORE_API const Widget* hitTest(const Layer& layer, double x, double y);
/// Whether the widget reacts to pointer input (interactive widgets only).
[[nodiscard]] ARINC661_CORE_API bool isInteractiveWidget(const Widget& widget);

/// Width/height a widget occupies on the display: its Width/Height when
/// positive, otherwise a sensible size by widget type (hit-testing, drawing).
struct ARINC661_CORE_API Extent {
    std::int64_t w{0};
    std::int64_t h{0};
};
[[nodiscard]] ARINC661_CORE_API Extent effectiveExtent(const Widget& widget);

} // namespace arinc661
