// The builtin commands of the editor, split by category (internal to the
// library). registerBuiltinCommands() calls every register* function once.
#pragma once

#include "arinc661/editor/commands.h"

namespace arinc661::editor {

void registerDfCommands(CommandRegistry& registry);
void registerLayerCommands(CommandRegistry& registry);
void registerWidgetCommands(CommandRegistry& registry);
void registerParamCommands(CommandRegistry& registry);
void registerGraphicsCommands(CommandRegistry& registry);
void registerHistoryCommands(CommandRegistry& registry);
void registerHelpCommands(CommandRegistry& registry);
void registerScreenshotCommands(CommandRegistry& registry);

} // namespace arinc661::editor
