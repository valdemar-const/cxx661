// The CDS runtime: applies the commands of the User Applications to the
// layers/widgets of the definition and produces the notifications the CDS
// sends back (ARINC 661 Part 1, 4.5.4). GUI-free and socket-free: the
// transports hand it byte buffers.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/model.h"
#include "arinc661/core/protocol.h"

namespace arinc661 {

struct ARINC661_CORE_API RuntimeOptions {
    /// Byte order of the notifications produced by user interaction (which
    /// are not replies to a request).
    bool bigEndian{true};
    /// Whether a UA may change parameters of a layer while it is not active
    /// (ARINC 661 says no; the standard behaviour is the default).
    bool strictActivation{true};
    /// Layers are visible as soon as they are loaded (server.autoVisible).
    bool autoVisible{true};
    /// Send A661_NOTE_LAYER_IS_ACTIVE / INACTIVE after a UA request.
    bool layerNotifications{true};
};

struct ARINC661_CORE_API ApplyStats {
    std::size_t blocks{0};  // layer blocks in the message
    std::size_t applied{0}; // parameters and requests applied
    std::size_t errors{0};  // error notifications sent back
};

/// One line of the run-time trace (shown in the log panels).
struct ARINC661_CORE_API RuntimeTrace {
    enum class Kind { Set, Request, Error, Event, Note };
    Kind kind{Kind::Set};
    std::uint8_t layer{0};
    std::uint16_t context{0};
    WidgetId widget{0};
    std::uint16_t id{0};
    std::string text;
};

/// Simulated Cockpit Display System.
class ARINC661_CORE_API CdsRuntime {
public:
    explicit CdsRuntime(CdsDefinition& def, RuntimeOptions options = {});

    /// Applies one UA message and returns the reply (error notifications and
    /// layer notifications) in the byte order of the request. Malformed
    /// messages yield an A661_ERR_BAD_COMMAND notification when the layer
    /// could be read.
    std::vector<std::uint8_t> applyMessage(std::span<const std::uint8_t> message, ApplyStats& stats);
    std::vector<std::uint8_t> applyMessage(std::span<const std::uint8_t> message);

    // --- direct API (GUI, tests) -----------------------------------------
    /// Sets a run-time parameter by name. Fails when the parameter is not
    /// run-time settable or the value has the wrong type.
    bool setParameter(Layer& layer, Widget& widget, std::string_view paramName, const PropValue& value,
                      std::string* error = nullptr);
    bool setLayerVisible(LayerId layer, bool visible);
    bool setLayerActive(LayerId layer, bool active);
    bool focusWidget(LayerId layer, WidgetId widget);

    // --- events produced by the display ------------------------------------
    /// Queues a widget event (A661_NOTIFY_WIDGET_EVENT) carrying `values`.
    /// The event definition comes from the catalogue; the parameters of the
    /// event are set on the widget as well.
    void pushWidgetEvent(const Layer& layer, Widget& widget, ParamHexId eventId, std::span<const PropValue> values);
    void pushWidgetEvent(const Layer& layer, Widget& widget, std::string_view eventArincId);
    /// Queues a layer notification (A661_NOTIFY_LAYER_EVENT).
    void pushLayerEvent(const Layer& layer, std::uint16_t noteId);
    [[nodiscard]] bool hasNotifications() const { return !notifications_.empty(); }
    /// Hands out all queued notifications as one message (empty when none).
    std::vector<std::uint8_t> takeNotifications();

    // --- user interaction on the display -----------------------------------
    enum class PointerAction { Down, Up, Move, Enter, Leave };
    /// Feeds a pointer event on an interactive widget: buttons press/release,
    /// toggles and check buttons flip, edit boxes report. Coordinates are in
    /// layer units (used for sliders).
    void handlePointer(Layer& layer, Widget& widget, PointerAction action, double x, double y);
    /// Flips the state widget (toggle / check / multi-state button) and reports it.
    void toggle(Layer& layer, Widget& widget);
    /// Sets the value of a slider from a pointer position and reports it.
    void dragValue(Layer& layer, Widget& widget, double x, double y);
    /// Commits text typed into an edit box (A661_EVT_STRING_CONFIRMED).
    void commitText(Layer& layer, Widget& widget, std::string_view text);
    /// Selects an entry of a combo box / scroll list (A661_EVT_SEL_ENTRY_CHANGE).
    void selectEntry(Layer& layer, Widget& widget, int entry);

    [[nodiscard]] bool isPressed(const Layer& layer, WidgetId widget) const;

    // --- change tracking ---------------------------------------------------
    /// Increased whenever something the renderer draws changed.
    [[nodiscard]] std::uint64_t revision() const { return revision_; }
    /// Called after each visible change (the GUI schedules a repaint).
    std::function<void()> onChanged;
    /// Called after each notification was queued (the transport sends it).
    std::function<void()> onNotification;
    /// Called for every parameter set (server property panels).
    std::function<void(const Layer&, const Widget&, std::string_view)> onParameterChanged;
    /// Trace of the last applied message (log panels).
    std::vector<RuntimeTrace> trace;
    std::size_t maxTrace{500};

    [[nodiscard]] const CdsDefinition& definition() const { return def_; }
    [[nodiscard]] CdsDefinition& definition() { return def_; }
    [[nodiscard]] const RuntimeOptions& options() const { return options_; }

    /// Text of the value for the trace / the property panels.
    [[nodiscard]] static std::string describe(const PropValue& value);

private:
    void changed();
    void record(RuntimeTrace::Kind kind, const proto::LayerBlock& block, WidgetId widget, std::uint16_t id,
                std::string text);
    void sendError(proto::MessageWriter& writer, const proto::LayerBlock& block, std::uint16_t errorType,
                   const std::string& reason);
    /// Applies one A661_CMD_SET_PARAMETER command content.
    bool setParameters(const proto::LayerBlock& block, Layer& layer, std::span<const std::uint8_t> content,
                       proto::MessageWriter& reply, ApplyStats& stats);
    bool applyRequest(const proto::LayerBlock& block, Layer& layer, std::span<const std::uint8_t> content,
                      proto::MessageWriter& reply, ApplyStats& stats);
    bool applyArray(const Widget& widget, const catalog::MessageDef& message, std::vector<PropValue>& cells,
                    std::string& error);
    void appendEvent(proto::MessageWriter& writer, const Layer& layer, const Widget& widget, ParamHexId eventId,
                     std::span<const PropValue> values);

    CdsDefinition& def_;
    RuntimeOptions options_;
    std::uint64_t revision_{1};
    std::vector<std::uint8_t> notifications_;
    std::vector<WidgetId> pressed_;
};

/// Finds the deepest visible widget of the layer under a point, drawn on
/// top (children win over their container; the last widgets of the layer
/// over the first ones). Disabled widgets are skipped unless
/// `requireEnabled` is false (the editor picks them too). nullptr outside
/// every widget.
[[nodiscard]] ARINC661_CORE_API Widget* hitTest(Layer& layer, double x, double y, bool requireEnabled = true);
[[nodiscard]] const Widget* hitTest(const Layer& layer, double x, double y, bool requireEnabled = true);

/// Whether the widget occupies the point (layer units).
[[nodiscard]] ARINC661_CORE_API bool contains(const Widget& widget, double x, double y);

} // namespace arinc661
