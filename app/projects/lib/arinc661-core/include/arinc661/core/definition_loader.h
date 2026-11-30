// Reading and writing ARINC 661 XML files: Definition Files (layers and
// widgets), symbol definition files and picture definition files.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/model.h"
#include "arinc661/core/widget_library.h"

namespace arinc661 {

struct LoadResult {
    bool ok{true};
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::size_t layers{0};   // for Definition Files
    std::size_t items{0};    // symbols or pictures loaded

    void error(std::string msg)
    {
        ok = false;
        errors.push_back(std::move(msg));
    }
    void warning(std::string msg) { warnings.push_back(std::move(msg)); }
};

/// XML (pugixml backed) loader/writer for the ARINC 661 file formats.
class ARINC661_CORE_API DefinitionLoader {
public:
    explicit DefinitionLoader(const WidgetLibrary& library = WidgetLibrary::standard());

    /// Parses a Definition File (`<arinc661_1><model><layer>...`) and appends
    /// its layers to `out`. Layers of other files are left untouched.
    LoadResult loadDefinitionFile(const std::filesystem::path& file, CdsDefinition& out) const;
    /// Parses a symbol definition file (`<symbolDefinition><symbol>...`).
    LoadResult loadSymbols(const std::filesystem::path& file, CdsDefinition& out) const;
    /// Parses a picture definition file (`<pictureDefinition><picture>...`);
    /// picture file names are resolved against `picturesDir`.
    LoadResult loadPictures(const std::filesystem::path& file, CdsDefinition& out,
                            const std::filesystem::path& picturesDir) const;

    /// Writes every layer of `def` to one Definition File. Returns false when
    /// the file cannot be written.
    bool writeDefinitionFile(const CdsDefinition& def, const std::filesystem::path& file) const;

    /// Writes the XML text of the layers (same as writeDefinitionFile, in memory).
    [[nodiscard]] std::string definitionToXml(const CdsDefinition& def) const;

    // --- factory helpers used by the editor -------------------------------
    /// New widget of `type` with the library defaults as properties.
    [[nodiscard]] Widget makeWidget(std::string_view type, WidgetId id, std::string name) const;
    /// New layer 10000x10000 with a basic panel filling it.
    [[nodiscard]] Layer makeLayer(LayerId id, std::string name) const;
    /// Props of a widget type with their default raw text.
    [[nodiscard]] std::vector<Prop> defaultProps(std::string_view type) const;

    [[nodiscard]] const WidgetLibrary& library() const { return library_; }

    /// Parses the property text against the library; unknown parameter names
    /// are kept as strings so the editor does not lose them.
    [[nodiscard]] PropValue parse(const std::string& widgetType, std::string_view name,
                                  std::string_view raw) const;

private:
    const WidgetLibrary& library_;
};

} // namespace arinc661
