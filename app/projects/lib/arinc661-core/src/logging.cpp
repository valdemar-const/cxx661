#include "arinc661/core/logging.h"

#include <mutex>
#include <vector>

#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/pattern_formatter.h>

namespace arinc661::log {

namespace {

constexpr std::size_t kRingSize = 512;

struct Registry {
    std::mutex mutex;
    std::vector<std::shared_ptr<spdlog::logger>> loggers;
    spdlog::sink_ptr sink;
    spdlog::level::level_enum level{spdlog::level::info};
};

Registry& registry()
{
    static Registry r;
    return r;
}

} // namespace

std::shared_ptr<spdlog::logger> get(std::string_view name)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& l : r.loggers) {
        if (l->name() == name) {
            return l;
        }
    }
    auto logger = std::make_shared<spdlog::logger>(std::string(name));
    if (r.sink) {
        logger->sinks().push_back(r.sink);
        logger->set_level(r.level);
    } else {
        // keep the start-up messages until the real sink is installed
        auto ring = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(kRingSize);
        ring->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
        logger->sinks().push_back(ring);
        logger->set_level(spdlog::level::trace);
    }
    spdlog::register_logger(logger);
    r.loggers.push_back(logger);
    return logger;
}

void configure(spdlog::sink_ptr sink, spdlog::level::level_enum level)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    r.sink = sink;
    r.level = level;
    for (const auto& l : r.loggers) {
        for (const auto& s : l->sinks()) {
            if (auto ring = std::dynamic_pointer_cast<spdlog::sinks::ringbuffer_sink_mt>(s); ring != nullptr) {
                for (const auto& msg : ring->last_raw()) {
                    sink->log(msg);
                }
            }
        }
        l->sinks().clear();
        l->sinks().push_back(sink);
        l->set_level(level);
    }
}

void flushAll()
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& l : r.loggers) {
        l->flush();
    }
}

std::string hex(std::span<const std::byte> bytes, std::size_t maxBytes)
{
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    const std::size_t n = std::min(bytes.size(), maxBytes);
    out.reserve(n * 3 + 4);
    for (std::size_t i = 0; i < n; ++i) {
        if (i != 0) out.push_back(' ');
        const auto b = static_cast<std::uint8_t>(bytes[i]);
        out.push_back(digits[b >> 4U]);
        out.push_back(digits[b & 0x0FU]);
    }
    if (n < bytes.size()) {
        out += " ...";
    }
    return out;
}

} // namespace arinc661::log
