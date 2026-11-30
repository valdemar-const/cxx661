// Logging: named loggers of the toolkit (spdlog) and a small helper to
// install sinks. Libraries only use the loggers; the programs decide where
// the messages go (console, file, a panel in the window).
#pragma once

#include <memory>
#include <string_view>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#include "arinc661/core/export.h"

namespace arinc661::log {

/// Logger names used across the libraries.
inline constexpr std::string_view server = "j661.server";
inline constexpr std::string_view net = "j661.net";
inline constexpr std::string_view protocol = "j661.protocol";
inline constexpr std::string_view render = "j661.render";
inline constexpr std::string_view client = "j661.client";
inline constexpr std::string_view editor = "j661.editor";

/// Creates (or returns) a named logger. Before `configure()` the loggers
/// keep their records in memory; `configure()` moves them to the real sinks
/// so nothing written during start-up is lost.
ARINC661_CORE_API std::shared_ptr<spdlog::logger> get(std::string_view name);

/// Registers the sink with every toolkit logger and releases the buffered
/// start-up messages into it.
ARINC661_CORE_API void configure(spdlog::sink_ptr sink, spdlog::level::level_enum level);

/// Flushes all loggers.
ARINC661_CORE_API void flushAll();

/// spdlog formatting of a byte buffer as "41 36 36 31 ...".
ARINC661_CORE_API std::string hex(std::span<const std::byte> bytes, std::size_t maxBytes = 64);

} // namespace arinc661::log
