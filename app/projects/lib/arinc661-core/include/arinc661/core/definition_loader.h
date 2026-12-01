// Reading and writing the ARINC 661 XML files of a configuration: Definition
// Files (applications, layers and widgets), symbol definition files, picture
// definition files, the graphics configuration and the cockpit window
// configuration. Backed by pugixml.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/model.h"
#include "arinc661/core/widget_catalog.h"

namespace arinc661 {

struct ARINC661_CORE_API LoadResult {
    bool ok{true};
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::size_t layers{0};   // Definition Files
    std::size_t items{0};    // symbols, pictures, colours ... loaded

    void error(std::string msg)
    {
        ok = false;
        errors.push_back(std::move(msg));
    }
    void warning(std::string msg) { warnings.push_back(std::move(msg)); }
};

/// One window of the cockpit configuration file (server.windows): the files
/// it loads and the displays it defines.
struct ARINC661_CORE_API CockpitConfig {
    AppliId appliId{1};
    std::vector<std::filesystem::path> definitionFiles; // relative to the file's directory
    std::vector<DisplayDef> displays;
    Color border{Color::white};
    int borderWidth{3};
};

/// XML loader/writer for the ARINC 661 file formats.
class ARINC661_CORE_API DefinitionLoader {
public:
    explicit DefinitionLoader(const WidgetCatalog& catalog) : catalog_(catalog) {}

    /// Parses a Definition File (`<a661_df><model>...<a661_layer>...`) and
    /// appends its layers to `def`. Unknown widget types and parameters are
    /// reported as warnings (or errors when `strict`).
    LoadResult loadDefinitionFile(const std::filesystem::path& file, CdsDefinition& def, bool strict = false) const;
    /// Parses a symbol definition file (`<symboltable><symboldefn>...`).
    LoadResult loadSymbols(const std::filesystem::path& file, CdsDefinition& def) const;
    /// Parses a picture definition file (`<pictures><picture index name url/>`);
    /// picture files are resolved against the file's directory (or baseURL).
    LoadResult loadPictures(const std::filesystem::path& file, CdsDefinition& def) const;
    /// Parses the graphics configuration (`<graphicConfig>...`).
    LoadResult loadGraphics(const std::filesystem::path& file, CdsDefinition& def) const;
    /// Parses the cockpit window configuration (`<cockpit>...`).
    LoadResult loadCockpit(const std::filesystem::path& file, CockpitConfig& cockpit) const;

    /// Writes the layers of one Definition File (`layers` must share `file`).
    bool writeDefinitionFile(const std::vector<const Layer*>& layers, const std::filesystem::path& file) const;
    /// XML text of one Definition File (the layers sharing an application).
    [[nodiscard]] std::string definitionToXml(const std::vector<const Layer*>& layers) const;

    // --- factory helpers used by the editor -------------------------------
    /// Props of a widget type with their default raw text (new widget).
    [[nodiscard]] std::vector<Prop> defaultProps(std::string_view type) const;
    /// Parses the property text of a widget type against the catalogue;
    /// unknown parameters come back as text so nothing is lost.
    [[nodiscard]] PropValue parse(const std::string& widgetType, std::string_view name, std::string_view raw,
                                  const GraphicsConfig* graphics) const;

    [[nodiscard]] const WidgetCatalog& catalog() const { return catalog_; }

private:
    const WidgetCatalog& catalog_;
};

/// Loose value of a text attribute of files the catalogue does not describe
/// (symbol tables): integer, real, A661_TRUE/FALSE or the text itself.
[[nodiscard]] ARINC661_CORE_API PropValue parseLoose(std::string_view text);
/// XML-escaped text (&, <, >, ").
[[nodiscard]] ARINC661_CORE_API std::string xmlEscape(std::string_view text);

} // namespace arinc661
