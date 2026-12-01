#include "arinc661/editor/document.h"

#include "arinc661/editor/suggest.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace arinc661::editor {

Value Document::toJson() const
{
    Value out = Value::object();
    out["name"] = name;
    out["file"] = file.empty() ? Value(nullptr) : Value(file.string());
    JsonArray ids;
    for (LayerId id : layerIds) ids.push_back(id);
    out["layers"] = ids;
    out["shown_layer"] = shownLayer;
    out["modified"] = modified();
    out["new"] = newFile;
    out["history"] = history.toJson();
    return out;
}

EditorSession::EditorSession(CdsDefinition& definition) : definition_(definition)
{
    std::error_code ec;
    base_ = std::filesystem::current_path(ec);
    if (ec) base_.clear();
}

EditorSession::~EditorSession() = default;

// ---------------------------------------------------------------------------
// documents
// ---------------------------------------------------------------------------

Document* EditorSession::documentByName(std::string_view name) const
{
    for (const auto& doc : documents_) {
        if (doc->name == name) return doc.get();
    }
    return nullptr;
}

Document* EditorSession::documentOfLayer(LayerId layer) const
{
    for (const auto& doc : documents_) {
        if (doc->layerIds.count(layer) != 0) return doc.get();
    }
    return nullptr;
}

Document* EditorSession::documentOfFile(const std::filesystem::path& file) const
{
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(file, ec);
    for (const auto& doc : documents_) {
        if (!doc->file.empty() && std::filesystem::equivalent(doc->file, canonical, ec)) return doc.get();
        if (ec) ec.clear();
    }
    return nullptr;
}

void EditorSession::setCurrent(Document* document)
{
    if (document == nullptr || document == current_) return;
    current_ = document;
    notify(ChangeNotice::Kind::CurrentChanged, current_);
}

Document* EditorSession::newDocument(std::string name, std::string* error)
{
    if (name.empty()) {
        name = "Default";
        for (int i = 1;; ++i) {
            if (documentByName(name) == nullptr) break;
            name = "Default_" + std::to_string(i);
        }
    } else if (documentByName(name) != nullptr) {
        if (error != nullptr) *error = "DF с именем '" + name + "' уже открыт";
        return nullptr;
    }
    const LayerId layerId = freeLayerId();
    Layer layer = CdsDefinition::makeLayer(catalog(), layerId, "Default", 1);
    layer.dfName = name;
    definition_.layers.push_back(std::move(layer));
    definition_.fixParents();
    auto owned = std::make_unique<Document>();
    owned->name = name;
    owned->shownLayer = layerId;
    owned->newFile = true;
    owned->history.markUnsaved();
    owned->history.setMaxEntries(maxHistoryEntries);
    if (inScript()) owned->history.setRun(scriptRun_); // a save of the run belongs to it
    owned->layerIds.insert(layerId);
    Document* doc = owned.get();
    documents_.push_back(std::move(owned));
    current_ = doc;
    notify(ChangeNotice::Kind::DocumentOpened, doc, layerId);
    return doc;
}

Document* EditorSession::openDocument(const std::filesystem::path& file, std::string* error, bool checkPolicy)
{
    const std::filesystem::path path = resolvePath(file);
    std::string allowed;
    if (checkPolicy && !pathAllowed(path, &allowed)) {
        if (error != nullptr) *error = allowed;
        return nullptr;
    }
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, ec);
    if (!std::filesystem::is_regular_file(canonical, ec)) {
        if (error != nullptr) *error = "'" + path.string() + "' не существует (или это не файл)";
        return nullptr;
    }
    if (Document* open = documentOfFile(canonical)) {
        setCurrent(open);
        return open;
    }
    const std::size_t before = definition_.layers.size();
    DefinitionLoader loader(catalog());
    LoadResult result = loader.loadDefinitionFile(canonical, definition_, false);
    if (!result.ok) {
        // nothing of a failed file stays in the model
        definition_.layers.resize(before);
        definition_.fixParents();
        if (error != nullptr) {
            std::ostringstream out;
            for (std::size_t i = 0; i < result.errors.size(); ++i) {
                if (i != 0) out << "; ";
                out << result.errors[i];
            }
            *error = "не удалось открыть '" + path.string() + "': " + out.str();
        }
        return nullptr;
    }
    definition_.fixParents();
    auto owned = std::make_unique<Document>();
    owned->file = canonical;
    for (std::size_t i = before; i < definition_.layers.size(); ++i) {
        const Layer& layer = definition_.layers[i];
        owned->layerIds.insert(layer.id);
        if (!layer.dfName.empty()) owned->name = layer.dfName;
        if (owned->shownLayer == 0) owned->shownLayer = layer.id;
    }
    if (owned->name.empty()) owned->name = canonical.stem().string();
    owned->history.setMaxEntries(maxHistoryEntries);
    Document* doc = owned.get();
    documents_.push_back(std::move(owned));
    current_ = doc;
    notify(ChangeNotice::Kind::DocumentOpened, doc, doc->shownLayer);
    return doc;
}

bool EditorSession::saveDocument(Document& document, const std::filesystem::path& target, std::string* error, bool checkPolicy)
{
    std::filesystem::path path = target.empty() ? document.file : resolvePath(target);
    if (path.empty()) {
        if (error != nullptr) *error = "у DF нет имени файла: передайте path";
        return false;
    }
    if (path.is_relative()) path = base_ / path;
    std::string allowed;
    if (checkPolicy && !pathAllowed(path, &allowed)) {
        if (error != nullptr) *error = allowed;
        return false;
    }
    std::vector<const Layer*> layers;
    for (Layer* layer : this->layers(document)) layers.push_back(layer);
    DefinitionLoader loader(catalog());
    if (!loader.writeDefinitionFile(layers, path)) {
        if (error != nullptr) *error = "не удалось записать '" + path.string() + "'";
        return false;
    }
    for (Layer* layer : this->layers(document)) {
        layer->file = path;
    }
    document.file = path;
    if (document.newFile) {
        document.name = path.stem().string();
        for (Layer* layer : this->layers(document)) layer->dfName = document.name;
        document.newFile = false;
    }
    document.history.markSaved("df.save", "сохранён файл " + path.filename().string(), object({{"path", path.string()}}));
    notify(ChangeNotice::Kind::Saved, &document);
    return true;
}

bool EditorSession::closeDocument(Document& document, bool force, std::string* error)
{
    if (document.modified() && !force) {
        if (error != nullptr) {
            *error = "DF '" + document.name + "' изменён и не сохранён; сохраните его (df.save{}) или передайте force=true";
        }
        return false;
    }
    std::erase_if(definition_.layers, [&](const Layer& layer) { return document.layerIds.count(layer.id) != 0; });
    definition_.fixParents();
    // a script that closes the document it changed: nothing of it stays to roll back
    std::erase_if(scriptParts_, [&document](const ScriptPart& part) { return part.document == &document; });
    std::erase_if(scriptMarks_, [&document](const ScriptMark& mark) { return mark.document == &document; });
    const auto it = std::find_if(documents_.begin(), documents_.end(), [&](const auto& doc) { return doc.get() == &document; });
    const bool wasCurrent = current_ == &document;
    if (it != documents_.end()) documents_.erase(it);
    if (wasCurrent) current_ = documents_.empty() ? nullptr : documents_.back().get();
    notify(ChangeNotice::Kind::DocumentClosed, nullptr);
    if (wasCurrent && current_ != nullptr) notify(ChangeNotice::Kind::CurrentChanged, current_);
    return true;
}

// ---------------------------------------------------------------------------
// access
// ---------------------------------------------------------------------------

std::vector<Layer*> EditorSession::layers(const Document& document) const
{
    std::vector<Layer*> out;
    for (Layer& layer : definition_.layers) {
        if (document.layerIds.count(layer.id) != 0) out.push_back(&layer);
    }
    return out;
}

Layer* EditorSession::layer(LayerId id) const
{
    return definition_.findLayer(id);
}

Layer* EditorSession::defaultLayer(const Document* document) const
{
    if (document == nullptr) document = current_;
    if (document == nullptr) return nullptr;
    if (document->shownLayer != 0) {
        if (Layer* shown = layer(document->shownLayer)) return shown;
    }
    const std::vector<Layer*> all = layers(*document);
    return all.empty() ? nullptr : all.front();
}

Widget* EditorSession::widget(LayerId layerId, WidgetId widgetId) const
{
    Layer* l = layer(layerId);
    return l != nullptr ? l->findWidget(widgetId) : nullptr;
}

LayerId EditorSession::freeLayerId() const
{
    LayerId id = 1;
    for (const Layer& layer : definition_.layers) id = std::max(id, layer.id + 1);
    return id;
}

WidgetId EditorSession::freeWidgetId(const Layer& layer) const
{
    std::set<WidgetId> ids;
    layer.walkWidgets([&ids](const Widget& w) {
        ids.insert(w.id);
        return true;
    });
    WidgetId id = 1;
    while (ids.count(id) != 0) ++id;
    return id;
}

std::string EditorSession::defaultWidgetName(const std::string& type)
{
    return camelCase(type);
}

std::string EditorSession::freeWidgetName(const Layer& layer, const std::string& type) const
{
    std::set<std::string> names;
    layer.walkWidgets([&names](const Widget& w) {
        names.insert(w.name);
        return true;
    });
    const std::string base = defaultWidgetName(type);
    std::string name = base;
    for (int i = 1; names.count(name) != 0; ++i) name = base + "_" + std::to_string(i);
    return name;
}

// ---------------------------------------------------------------------------
// the change protocol
// ---------------------------------------------------------------------------

std::vector<Layer> EditorSession::snapshot(const Document& document) const
{
    std::vector<Layer> out;
    for (Layer* layer : layers(document)) out.push_back(Layer(*layer));
    return out;
}

void EditorSession::replaceLayers(Document& document, const std::vector<Layer>& state)
{
    std::set<LayerId> ids;
    for (const Layer& layer : state) ids.insert(layer.id);
    // where the document's layers sit in the definition (they keep their place)
    std::size_t at = definition_.layers.size();
    for (std::size_t i = 0; i < definition_.layers.size(); ++i) {
        if (document.layerIds.count(definition_.layers[i].id) != 0) {
            at = i;
            break;
        }
    }
    std::erase_if(definition_.layers, [&](const Layer& layer) { return document.layerIds.count(layer.id) != 0; });
    definition_.layers.insert(definition_.layers.begin() + static_cast<std::ptrdiff_t>(at), state.begin(), state.end());
    definition_.fixParents();
    document.layerIds = ids;
    if (document.shownLayer == 0 || ids.count(document.shownLayer) == 0) {
        document.shownLayer = ids.empty() ? 0 : *ids.begin();
    }
}

void EditorSession::syncLayerIds(Document& document)
{
    std::set<LayerId> ids;
    for (Layer* layer : layers(document)) ids.insert(layer->id);
    document.layerIds = ids;
    if (document.shownLayer == 0 || ids.count(document.shownLayer) == 0) {
        document.shownLayer = ids.empty() ? 0 : *ids.begin();
    }
}

Document* EditorSession::historyDocument() const
{
    return commandDocument_;
}

void EditorSession::beginChange(const std::string& command, const std::string& description, const Value& params, Document& document,
                                 LayerId layerId)
{
    commandBefore_ = snapshot(document);
    commandDocument_ = &document;
    commandName_ = command;
    commandOpen_ = true;
    if (inScript()) {
        // the script's entry keeps the first state; every document the script
        // touches gets a part of its own
        ScriptPart* part = nullptr;
        for (ScriptPart& p : scriptParts_) {
            if (p.document == &document) part = &p;
        }
        if (part == nullptr) {
            scriptParts_.push_back(ScriptPart{&document, layerId, commandBefore_, {}});
            part = &scriptParts_.back();
        }
        part->layer = layerId;
        return;
    }
    HistoryEntry entry;
    entry.kind = EntryKind::Change;
    entry.command = command;
    entry.description = description;
    entry.params = params;
    entry.layer = layerId;
    entry.before = commandBefore_;
    document.history.begin(std::move(entry));
}

std::ptrdiff_t EditorSession::commitChange()
{
    if (!commandOpen_) return -1;
    commandOpen_ = false;
    Document& document = *commandDocument_;
    std::vector<Layer> after = snapshot(document);
    if (sameLayers(after, commandBefore_)) {
        if (!inScript()) document.history.rollback();
        return -1; // nothing changed
    }
    if (inScript()) {
        // the part of the document records the state after its last command so far
        for (ScriptPart& p : scriptParts_) {
            if (p.document == &document) {
                p.after = std::move(after);
                break;
            }
        }
        if (std::find(applied_.begin(), applied_.end(), commandName_) == applied_.end()) applied_.push_back(commandName_);
        return -1;
    }
    return document.history.commit(std::move(after));
}

void EditorSession::rollbackChange()
{
    if (!commandOpen_) return;
    commandOpen_ = false;
    Document& document = *commandDocument_;
    replaceLayers(document, commandBefore_);
    if (!inScript()) document.history.rollback();
}

void EditorSession::commitScriptEntry()
{
    if (!inScript()) return;
    std::vector<ScriptPart> parts = std::move(scriptParts_);
    scriptParts_.clear();
    const std::string description = scriptDescription_;
    const std::string command = scriptCommand_;
    const Value params = scriptParams_;
    const int run = scriptRun_;
    for (ScriptPart& part : parts) {
        if (part.document == nullptr || part.before.empty() || part.after.empty() || sameLayers(part.before, part.after)) continue;
        HistoryEntry entry;
        entry.kind = command == "script" ? EntryKind::Script : EntryKind::Change;
        entry.command = command;
        entry.description = description;
        entry.params = params;
        entry.layer = part.layer;
        entry.before = std::move(part.before);
        entry.run = run;
        part.document->history.setRun(run);
        part.document->history.begin(std::move(entry));
        part.document->history.commit(std::move(part.after));
    }
}

void EditorSession::beginScript(const std::string& firstLines, int run)
{
    beginGroup("скрипт: " + firstLines, "script");
    scriptParams_ = object({{"source", firstLines}});
    scriptRun_ = run;
    applied_.clear();
    // every document remembers where it stands; the entries a change pushes
    // over the redo branch are kept apart until the run ends
    for (const auto& doc : documents_) {
        scriptMarks_.push_back(ScriptMark{doc.get(), doc->history.position()});
        doc->history.setRun(run);
        doc->history.preserveRedo(true);
    }
}

void EditorSession::endScript()
{
    endGroup();
}

std::size_t EditorSession::rollbackScript(int run)
{
    // the documents the run changed: the parts not yet in the history, and the documents with entries of the run
    std::vector<Document*> touched;
    const auto mark = [&touched](Document* doc) {
        if (doc != nullptr && std::find(touched.begin(), touched.end(), doc) == touched.end()) touched.push_back(doc);
    };
    for (const ScriptPart& part : scriptParts_) {
        if (part.document == nullptr || part.before.empty()) continue;
        mark(part.document);
        if (!sameLayers(part.before, part.after)) replaceLayers(*part.document, part.before);
    }
    for (const auto& doc : documents_) {
        if (!doc->history.entriesOfRun(run).empty()) mark(doc.get());
    }
    scriptParts_.clear();
    scriptDescription_.clear();
    scriptCommand_.clear();
    scriptParams_ = nullptr;
    scriptRun_ = 0;
    for (const auto& doc : documents_) {
        doc->history.setRun(0);
        doc->history.preserveRedo(false);
    }
    for (Document* doc : touched) {
        std::ptrdiff_t position = doc->history.position();
        for (const ScriptMark& m : scriptMarks_) {
            if (m.document == doc) position = m.position;
        }
        if (const std::vector<Layer>* state = doc->history.rollbackRun(run, position); state != nullptr) replaceLayers(*doc, *state);
    }
    scriptMarks_.clear();
    for (Document* doc : touched) notify(ChangeNotice::Kind::HistoryMoved, doc);
    return touched.size();
}

void EditorSession::beginGroup(const std::string& description, const std::string& command)
{
    scriptDescription_ = description;
    scriptCommand_ = command;
    scriptParams_ = Value::object();
    scriptParts_.clear();
    scriptMarks_.clear();
    scriptRun_ = 0;
}

void EditorSession::endGroup()
{
    commitScriptEntry();
    commandDocument_ = nullptr;
    // the redo branch kept apart is dropped: the run ended well
    for (const auto& doc : documents_) {
        doc->history.preserveRedo(false);
        doc->history.dropStash();
        doc->history.setRun(0);
    }
    scriptParts_.clear();
    scriptMarks_.clear();
    scriptRun_ = 0;
    scriptDescription_.clear();
    scriptCommand_.clear();
    scriptParams_ = nullptr;
}

// ---------------------------------------------------------------------------
// history navigation
// ---------------------------------------------------------------------------

bool EditorSession::undo(std::size_t steps, std::string* error)
{
    commitScriptEntry();
    Document* doc = current_;
    if (doc == nullptr) {
        if (error != nullptr) *error = "нет открытого DF";
        return false;
    }
    bool moved = false;
    for (std::size_t i = 0; i < std::max<std::size_t>(steps, 1); ++i) {
        if (!doc->history.canUndo()) break;
        const std::vector<Layer>* state = doc->history.undo();
        if (state != nullptr) replaceLayers(*doc, *state);
        moved = true;
    }
    if (!moved) {
        if (error != nullptr) *error = "отменять нечего: история пуста или уже в начале";
        return false;
    }
    if (inScript()) applied_.push_back("undo");
    notify(ChangeNotice::Kind::HistoryMoved, doc);
    return true;
}

bool EditorSession::redo(std::size_t steps, std::string* error)
{
    commitScriptEntry();
    Document* doc = current_;
    if (doc == nullptr) {
        if (error != nullptr) *error = "нет открытого DF";
        return false;
    }
    bool moved = false;
    for (std::size_t i = 0; i < std::max<std::size_t>(steps, 1); ++i) {
        if (!doc->history.canRedo()) break;
        const std::vector<Layer>* state = doc->history.redo();
        if (state != nullptr) replaceLayers(*doc, *state);
        moved = true;
    }
    if (!moved) {
        if (error != nullptr) *error = "повторять нечего: нет отменённых записей";
        return false;
    }
    if (inScript()) applied_.push_back("redo");
    notify(ChangeNotice::Kind::HistoryMoved, doc);
    return true;
}

bool EditorSession::goTo(std::ptrdiff_t index, std::string* error)
{
    commitScriptEntry();
    Document* doc = current_;
    if (doc == nullptr) {
        if (error != nullptr) *error = "нет открытого DF";
        return false;
    }
    if (index < History::kStart || index >= static_cast<std::ptrdiff_t>(doc->history.size())) {
        if (error != nullptr) {
            *error = "записи с индексом " + std::to_string(index) + " нет; допустимо -1 … " +
                     std::to_string(static_cast<std::ptrdiff_t>(doc->history.size()) - 1);
        }
        return false;
    }
    const std::vector<Layer>* state = doc->history.goTo(index);
    if (state != nullptr) replaceLayers(*doc, *state);
    if (inScript()) applied_.push_back("history.goto");
    notify(ChangeNotice::Kind::HistoryMoved, doc);
    return true;
}

// ---------------------------------------------------------------------------
// files
// ---------------------------------------------------------------------------

void EditorSession::setBaseDirectory(const std::filesystem::path& directory)
{
    base_ = directory;
}

void EditorSession::setAllowedDirectories(const std::vector<std::filesystem::path>& directories)
{
    allowed_ = directories;
}

void EditorSession::allowDirectory(const std::filesystem::path& directory)
{
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(directory, ec);
    if (std::find(allowed_.begin(), allowed_.end(), canonical) == allowed_.end()) allowed_.push_back(canonical);
}

std::filesystem::path EditorSession::resolvePath(const std::filesystem::path& file) const
{
    if (file.empty() || file.is_absolute()) return file;
    return base_ / file;
}

bool EditorSession::pathAllowed(const std::filesystem::path& file, std::string* error) const
{
    if (file.empty()) return true;
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(file, ec);
    auto inside = [&](const std::filesystem::path& directory) {
        std::error_code ec2;
        const std::filesystem::path root = std::filesystem::weakly_canonical(directory, ec2);
        auto [rootEnd, mismatch] = std::mismatch(root.begin(), root.end(), canonical.begin(), canonical.end());
        return rootEnd == root.end();
    };
    if (allowed_.empty()) {
        if (inside(base_)) return true;
    } else {
        for (const std::filesystem::path& directory : allowed_) {
            if (inside(directory)) return true;
        }
    }
    if (error != nullptr) {
        std::string roots = allowed_.empty() ? base_.string() : std::string();
        if (!allowed_.empty()) {
            for (std::size_t i = 0; i < allowed_.size(); ++i) {
                if (i != 0) roots += ", ";
                roots += allowed_[i].string();
            }
        }
        *error = "файл '" + file.string() + "' вне разрешённых каталогов (" + roots + "); добавьте каталог в настройки [script].dirs";
    }
    return false;
}

void EditorSession::notify(ChangeNotice::Kind kind, Document* document, LayerId layerId, WidgetId widgetId)
{
    if (onChange == nullptr) return;
    ChangeNotice notice;
    notice.kind = kind;
    notice.document = document;
    notice.layer = layerId;
    notice.widget = widgetId;
    onChange(notice);
}

} // namespace arinc661::editor
