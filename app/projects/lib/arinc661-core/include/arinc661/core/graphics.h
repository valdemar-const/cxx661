// The graphics configuration of a CDS (ARINC 661 "graphics" file): the
// colour table, the font table, line styles, clippings, blinkings and
// animation frequencies that Definition Files refer to by index or by name.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/types.h"

namespace arinc661 {

struct ARINC661_CORE_API ColorEntry {
    int index{0};
    std::string name;
    Color color;
};

struct ARINC661_CORE_API FontEntry {
    int index{0};
    std::string name;
    int size{0}; // points; 0 = platform default
    bool bold{false};
    bool italic{false};
    std::string physicalName; // platform font family ("" = default)
};

struct ARINC661_CORE_API LineStyleEntry {
    int index{0};
    std::string name;
    int width{1};
    std::string cap{"butt"};
    std::string join{"miter"};
    std::vector<int> dash; // on/off lengths (thousandths); empty = solid
};

struct ARINC661_CORE_API ClipEntry {
    int index{0};
    std::string name;
    std::string path; // raw path text ("r1000,1000,2000,2000", "a..." ...)
};

struct ARINC661_CORE_API BlinkEntry {
    int index{0};
    std::string name;
    std::vector<int> scheme; // visible/invisible durations in milliseconds
    bool startVisible{true};
};

struct ARINC661_CORE_API FrequencyEntry {
    int index{0};
    std::string name;
    int delay{0}; // milliseconds
};

class ARINC661_CORE_API GraphicsConfig {
public:
    std::vector<ColorEntry> colors;
    int defaultColorIndex{0};
    std::vector<FontEntry> fonts;
    int defaultFontIndex{0};
    std::vector<LineStyleEntry> lineStyles;
    std::vector<ClipEntry> clippings;
    std::vector<BlinkEntry> blinkings;
    std::vector<FrequencyEntry> frequencies;

    [[nodiscard]] const ColorEntry* color(int index) const;
    [[nodiscard]] const ColorEntry* findColor(std::string_view name) const;
    /// Colour by index, falling back to the default colour, then to white.
    [[nodiscard]] Color colorValue(std::int64_t index) const;
    /// Resolves a Definition File colour (name or index); nullopt when unknown.
    [[nodiscard]] std::optional<std::int64_t> resolveColor(std::string_view text) const;

    [[nodiscard]] const FontEntry* font(int index) const;
    [[nodiscard]] const FontEntry* findFont(std::string_view name) const;
    [[nodiscard]] std::optional<std::int64_t> resolveFont(std::string_view text) const;

    [[nodiscard]] const LineStyleEntry* lineStyle(int index) const;
    [[nodiscard]] const ClipEntry* clip(int index) const;
    [[nodiscard]] const BlinkEntry* blinking(int index) const;
    [[nodiscard]] const FrequencyEntry* frequency(int index) const;

    /// Fills the empty tables with the default set of the toolkit (the
    /// colours of the ARINC 661 sample graphics file and one default font).
    void applyDefaults();
};

} // namespace arinc661
