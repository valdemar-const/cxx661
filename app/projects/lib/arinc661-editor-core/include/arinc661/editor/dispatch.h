// How work from other threads reaches the main (GUI) thread. The document
// and the windows live on the main thread; scripts run on a worker thread and
// the RPC server on its own, and both hand every command over through this
// queue. The GUI library implements it with wxWidgets events; tests and
// headless use run through an inline queue.
#pragma once

#include <functional>

#include "arinc661/editor/export.h"

namespace arinc661::editor {

class ARINC661_EDITOR_API MainThreadQueue {
public:
    virtual ~MainThreadQueue() = default;
    /// Runs `task` on the main thread, once.
    virtual void post(std::function<void()> task) = 0;
};

/// Runs every task immediately on the calling thread (tests, no GUI).
class ARINC661_EDITOR_API InlineQueue final : public MainThreadQueue {
public:
    void post(std::function<void()> task) override { task(); }
};

} // namespace arinc661::editor
