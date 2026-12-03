// The history, help and screenshot commands of the editor (see builtin_commands.cpp).
#include <algorithm>
#include <cmath>
#include <limits>

#include "command_helpers.h"
#include "builtin_commands.h"

namespace arinc661::editor {

using namespace commands_internal;

namespace {

// ---------------------------------------------------------------------------
// history
// ---------------------------------------------------------------------------

/// undo(n) / redo(n): one handler for both.
CommandResult historyStep(EditorSession& session, const Value& args, bool undo)
{
    const std::int64_t n = intOr(args, "n", 1);
    if (n <= 0) {
        return CommandResult::failure("BAD_VALUE", "n должно быть положительным", undo ? "undo() — на одну запись; undo{n=3} — на три" : "redo() — на одну запись; redo{n=3} — на три");
    }
    std::string error;
    if (!(undo ? session.undo(static_cast<std::size_t>(n), &error) : session.redo(static_cast<std::size_t>(n), &error))) {
        CommandResult r = CommandResult::failure("HISTORY", error, "записи истории: history.list()");
        r.next.push_back({"history.list()", "история"});
        return r;
    }
    Document* doc = session.current();
    const std::ptrdiff_t pos = doc->history.position();
    const char* verb = undo ? "undo" : "redo";
    CommandResult r = CommandResult::success(object({{"position", pos},
                                                      {"current", pos > 0 ? Value(pos - 1) : Value(nullptr)},
                                                      {"modified", doc->modified()},
                                                      {"can_undo", doc->history.canUndo()},
                                                      {"can_redo", doc->history.canRedo()}}),
                                             std::string(verb) + ": позиция в истории " + std::to_string(pos) + " (" + doc->name + ")");
    r.next.push_back({"history.list()", "записи истории"});
    if (doc->history.canRedo()) r.next.push_back({"redo()", "повторить"});
    if (undo && doc->history.canUndo()) r.next.push_back({"undo()", "ещё на одну запись"});
    return r;
}

// ---------------------------------------------------------------------------
// help
// ---------------------------------------------------------------------------

/// What a describe() name refers to.
struct Subject {
    enum class Kind { None, Command, Category, Widget, Param, ParamAny, Table, TableEntry } kind{Kind::None};
    const CommandSpec* command{nullptr};
    const CommandCategory* category{nullptr};
    const catalog::WidgetDef* widget{nullptr};
    const catalog::ParamDef* param{nullptr};
    std::optional<GraphicsTable> table;
    std::string entry;        // the entry of a table ("red" of colors)
    std::string widgetType;   // canonical "A661_PUSH_BUTTON"
    bool available{true};     // the widget type exists in the current supplement
    std::vector<std::string> widgetTypes; // ParamAny: the types that have the parameter (at most 8)
    std::size_t widgetCount{0};           // ParamAny: how many types have it
};

/// The widget type called `name`: with or without the A661_ prefix, any case, or its default name.
const catalog::WidgetDef* findWidgetType(const WidgetCatalog& catalog, std::string_view name, std::string& canonical, bool& available)
{
    available = true;
    if (const catalog::WidgetDef* def = catalog.find(name); def != nullptr) {
        canonical = def->arincId;
        return def;
    }
    const std::string needle = lower(name);
    const std::string bare = needle.starts_with("a661_") ? needle.substr(5) : needle;
    const catalog::WidgetDef* found = nullptr;
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        const catalog::WidgetDef& def = catalog::widgets[i];
        const std::string id = lower(def.arincId);
        const std::string idBare = id.starts_with("a661_") ? id.substr(5) : id;
        if (id == needle || idBare == bare || lower(camelCase(def.arincId)) == needle) {
            found = &def;
            break;
        }
    }
    if (found == nullptr) return nullptr;
    canonical = found->arincId;
    available = catalog.exists(found->arincId);
    return found;
}

Subject resolve(const CommandRegistry& registry, const WidgetCatalog& catalog, const GraphicsConfig& graphics, std::string_view name)
{
    Subject out;
    const std::string text(name);
    if (const CommandSpec* spec = registry.find(text); spec != nullptr) {
        out.kind = Subject::Kind::Command;
        out.command = spec;
        return out;
    }
    if (const CommandCategory* category = registry.category(text); category != nullptr) {
        out.kind = Subject::Kind::Category;
        out.category = category;
        return out;
    }
    for (const CommandCategory& category : registry.categories()) {
        if (lower(category.title) == lower(text) || lower(category.name) == lower(text)) {
            out.kind = Subject::Kind::Category;
            out.category = &category;
            return out;
        }
    }
    // "A661_PUSH_BUTTON" or "A661_PUSH_BUTTON.LabelString"
    const std::size_t dot = text.find('.');
    const std::string typePart = dot == std::string::npos ? text : text.substr(0, dot);
    std::string canonical;
    bool available = true;
    if (const catalog::WidgetDef* def = findWidgetType(catalog, typePart, canonical, available); def != nullptr) {
        out.widget = def;
        out.widgetType = canonical;
        out.available = available;
        if (dot == std::string::npos) {
            out.kind = Subject::Kind::Widget;
            return out;
        }
        const std::string paramPart = lower(text.substr(dot + 1));
        for (std::uint16_t i = 0; i < def->paramCount; ++i) {
            if (lower(def->params[i].name) == paramPart || lower(def->params[i].arincId) == paramPart) {
                out.kind = Subject::Kind::Param;
                out.param = &def->params[i];
                return out;
            }
        }
        // the parameter is unknown but the widget is known: the caller gets the parameters suggested
        out.widgetType = canonical;
        return out;
    }
    // a parameter name without a widget type ("StyleSet", "PosX"): the first type of the
    // supplement that has it describes the parameter, the other types are listed
    if (dot == std::string::npos) {
        std::size_t total = 0;
        const std::vector<std::string> types = paramTypes(catalog, text, 8, &total);
        if (!types.empty()) {
            out.kind = Subject::Kind::ParamAny;
            out.widgetType = types.front();
            out.widgetTypes = types;
            out.widgetCount = total;
            if (const catalog::WidgetDef* def = catalog.find(types.front()); def != nullptr) {
                out.param = catalog.findParam(types.front(), text);
                out.widget = def;
            }
            if (out.param != nullptr) return out;
            out.kind = Subject::Kind::None;
        }
    }
    // a graphics table ("colors") or one of its entries ("colors.red")
    if (const std::optional<GraphicsTable> table = graphicsTable(graphics, typePart); table.has_value()) {
        out.table = table;
        if (dot == std::string::npos) {
            out.kind = Subject::Kind::Table;
            return out;
        }
        out.entry = text.substr(dot + 1);
        for (const Value& e : table->entries) {
            if (containsIgnoreCase(stringOr(e, "name", ""), out.entry) || stringOr(e, "index", "") == out.entry) {
                out.kind = Subject::Kind::TableEntry;
                return out;
            }
        }
        out.kind = Subject::Kind::Table; // the entry is unknown: the table is described, the names suggested
        return out;
    }
    return out;
}

/// Every name describe() understands (for the suggestions).
std::vector<std::string> describeNames(const CommandRegistry& registry, const WidgetCatalog& catalog)
{
    std::vector<std::string> names;
    for (const CommandSpec* spec : registry.all()) names.push_back(spec->name);
    for (const CommandCategory& category : registry.categories()) names.push_back(category.name);
    for (const catalog::WidgetDef* def : catalog.widgets()) names.push_back(def->arincId);
    for (const std::string& table : graphicsTableNames()) names.push_back(table);
    return names;
}

Value commandOverview(const CommandRegistry& registry, const EditorSession& session)
{
    Value out = Value::object();
    out["kind"] = "overview";
    out["message"] = "опишите команду, виджет, параметр или таблицу графики: describe(\"widget.add\"), describe(\"A661_PUSH_BUTTON\"), "
                     "describe(\"A661_PUSH_BUTTON.Visible\"), describe(\"colors\")";
    JsonArray sections;
    for (const CommandCategory& category : registry.categories()) {
        JsonArray commands;
        for (const CommandSpec* spec : registry.inCategory(category.name)) {
            commands.push_back(object({{"name", spec->name}, {"summary", spec->summary}, {"signature", CommandRegistry::signature(*spec)},
                                       {"example", CommandRegistry::exampleFor(*spec, &session)}}));
        }
        sections.push_back(object({{"name", category.name}, {"title", category.title}, {"description", category.description}, {"commands", commands}}));
    }
    out["sections"] = sections;
    out["widget_types"] = static_cast<std::int64_t>(session.catalog().widgets().size());
    out["graphics_tables"] = graphicsTableNames();
    return out;
}

Value categoryJson(const CommandCategory& category, const CommandRegistry& registry, const EditorSession& session)
{
    JsonArray commands;
    for (const CommandSpec* spec : registry.inCategory(category.name)) {
        commands.push_back(object({{"name", spec->name}, {"summary", spec->summary}, {"signature", CommandRegistry::signature(*spec)},
                                   {"modifies", spec->modifies}, {"example", CommandRegistry::exampleFor(*spec, &session)}}));
    }
    return object({{"kind", "section"}, {"name", category.name}, {"title", category.title}, {"description", category.description}, {"commands", commands}});
}

/// The description of a graphics table (what describe("colors") answers); `example` uses an
/// entry of the table on a widget that has the parameter of the table.
Value tableJson(const GraphicsTable& table, const std::string& example)
{
    Value out = object({{"kind", "table"}, {"table", table.name}, {"title", table.title}, {"count", table.entries.size()}, {"entries", table.entries}});
    if (table.defaultIndex != 0) out["default"] = table.defaultIndex;
    out["param"] = table.paramName;
    out["example"] = example;
    return out;
}

/// The description of a widget type of the catalogue (available in the current supplement or not).
Value widgetJson(const WidgetCatalog& catalog, const catalog::WidgetDef& def, bool available)
{
    Value out = Value::object();
    out["kind"] = "widget";
    out["name"] = def.arincId;
    out["hex_id"] = arinc661::hex(def.hexId);
    out["category"] = categoryName(def.category);
    out["category_title"] = categoryTitle(def.category);
    out["container"] = def.container;
    out["supplement"] = object({{"min", def.suppMin}, {"max", def.suppMax}});
    out["available"] = available;
    if (!available) {
        out["message"] = "тип есть в каталоге с supplement " + std::to_string(def.suppMin) + " по " + std::to_string(def.suppMax) +
                         ", а открыт DF для supplement " + std::to_string(catalog.supplement()) + ": добавить его нельзя";
    }
    out["default_name"] = camelCase(def.arincId);
    JsonArray params;
    for (std::uint16_t i = 0; i < def.paramCount; ++i) params.push_back(paramDefJson(def.params[i], def.arincId));
    out["params"] = params;
    JsonArray messages;
    if (available) {
        for (const catalog::MessageDef* m : catalog.messages(def.arincId)) {
            JsonArray parts;
            for (std::uint8_t i = 0; i < m->partCount; ++i) parts.push_back(m->parts[i]);
            messages.push_back(object({{"name", m->arincId},
                                       {"hex_id", arinc661::hex(m->hexId)},
                                       {"structure", m->structure},
                                       {"parts", parts},
                                       {"supplement", object({{"min", m->suppMin}, {"max", m->suppMax}})}}));
        }
    }
    out["messages"] = messages;
    JsonArray events;
    for (std::uint8_t i = 0; i < def.eventCount; ++i) {
        events.push_back(object({{"name", def.events[i].arincId}, {"hex_id", arinc661::hex(def.events[i].hexId)}, {"params", def.events[i].paramCount}}));
    }
    out["events"] = events;
    out["example"] = "widget.add{type=\"" + std::string(def.arincId) + "\"}";
    return out;
}

Value paramJsonFull(const catalog::ParamDef& def, const std::string& widgetType)
{
    Value out = paramDefJson(def, widgetType.c_str());
    out["kind"] = "param";
    out["widget"] = widgetType;
    if (def.enumeratorCount > 0) {
        JsonArray enumerators;
        for (std::uint8_t i = 0; i < def.enumeratorCount; ++i) {
            enumerators.push_back(object({{"name", def.enumerators[i].name}, {"value", def.enumerators[i].value}}));
        }
        out["enumerators"] = enumerators;
    }
    return out;
}

/// The first calls of hello(): they work on any DF (no layer, no widget of a particular file).
JsonArray startCalls(const EditorSession& session)
{
    JsonArray start;
    const Document* doc = session.current();
    if (doc == nullptr) {
        start.push_back(object({{"call", "df.open{path=\"sampleFiles/ARINC_WidgetSet1.xml\"}"}, {"why", "открыть образец DF (или df.new{} — новый)"}}));
    }
    start.push_back(object({{"call", "layers.list{}"}, {"why", "слои DF"}}));
    start.push_back(object({{"call", "widgets.tree{}"}, {"why", "дерево виджетов показанного слоя"}}));
    start.push_back(object({{"call", "widget.add{type=\"A661_PUSH_BUTTON\"}"}, {"why", "добавить кнопку в показанный слой"}}));
    start.push_back(object({{"call", "local b = widget.add{type=\"A661_PUSH_BUTTON\"}\nparam.set{widget=b.data.id, name=\"LabelString\", value=\"Привет\"}"},
                            {"why", "добавить кнопку и задать надпись (один запуск — одна запись истории)"}}));
    if (doc != nullptr) {
        if (Layer* layer = session.defaultLayer(); layer != nullptr) {
            if (const Widget* button = firstWidgetWith(*layer, "LabelString"); button != nullptr) {
                start.push_back(object({{"call", "param.set{widget=" + std::to_string(button->id) + ", name=\"LabelString\", value=\"Привет\"}"},
                                        {"why", "надпись виджета " + button->name}}));
            }
        }
    }
    start.push_back(object({{"call", "screenshot{}"}, {"why", "снимок показанного слоя"}}));
    start.push_back(object({{"call", "undo()"}, {"why", "отменить"}}));
    return start;
}

Value helloJson(const CommandRegistry& registry, const EditorSession& session)
{
    Value out = Value::object();
    out["name"] = session.apiInfo.name;
    out["version"] = session.apiInfo.version;
    out["url"] = session.apiInfo.url;
    out["what"] = "Редактор Definition Files ARINC 661 (cxx661). Один API для человека, Lua-скриптов и агентов: команды над открытым DF.";
    out["df"] = "DF — XML-файл ARINC 661: a661_df → a661_layer (идентификатор, приложение, контекст, размер в 1/100 мм) → "
                "виджеты a661_widget с параметрами. Имена и допустимые значения параметров — в каталоге: describe(\"A661_PUSH_BUTTON\").";
    JsonArray how;
    how.push_back("Команда — имя с точкой и таблица аргументов: widget.add{type=\"A661_PUSH_BUTTON\"}; по JSON-RPC то же самое: "
                  "method = \"widget.add\", params = {type = \"A661_PUSH_BUTTON\"}. Без layer команда берёт показанный слой.");
    how.push_back("Забытый параметр или имя — не только ошибка, а подсказка: в ответе suggest («возможно, вы имели в виду»), hint и next (что вызвать дальше).");
    how.push_back("Команда без аргументов отвечает своим описанием; describe() без аргументов — обзором всех разделов; describe(\"команда\") перечисляет ключи data и их типы.");
    how.push_back("Неверный аргумент, который команда всё же приняла (x/y у типа без PosX), приходит в warnings ответа.");
    how.push_back("Каждое изменение DF — запись истории; undo() откатывает. Один запуск скрипта — одна запись; ошибочный запуск откатывается целиком (rolled_back: true).");
    out["how"] = how;
    out["start"] = startCalls(session);
    JsonArray sections;
    for (const CommandCategory& category : registry.categories()) sections.push_back(object({{"name", category.name}, {"title", category.title}}));
    out["sections"] = sections;
    out["commands"] = static_cast<std::int64_t>(registry.all().size());
    if (const Document* doc = session.current()) {
        out["document"] = object({{"name", doc->name},
                                  {"file", doc->file.empty() ? Value(nullptr) : Value(doc->file.string())},
                                  {"modified", doc->modified()},
                                  {"layers", doc->layerIds.size()}});
    } else {
        out["document"] = nullptr;
    }
    return out;
}

// ---------------------------------------------------------------------------
// screenshot
// ---------------------------------------------------------------------------

std::int64_t rectPart(const Value& rect, std::size_t index, const char* key, std::int64_t fallback)
{
    if (rect.is_array() && index < rect.size()) {
        const Value& v = rect.at(index);
        if (v.is_number_integer()) return v.get<std::int64_t>();
        if (v.is_number_float()) return static_cast<std::int64_t>(v.get<double>());
        return fallback;
    }
    if (rect.is_object()) return intOr(rect, key, fallback);
    return fallback;
}

} // namespace

// ---------------------------------------------------------------------------
// registration
// ---------------------------------------------------------------------------

void registerHistoryCommands(CommandRegistry& registry)
{
    registry.add({"undo", "history", "Отменить",
                  "Отменить последнюю запись истории (или n записей). Запись — одно изменение или весь запуск скрипта.",
                  {{"n", ParamType::Integer, false, "на сколько записей", {}, "", "1"}},
                  historyKeys(), "undo()", false, {"redo", "history.list", "history.goto"}},
                 [](EditorSession& session, const Value& args) { return historyStep(session, args, true); });

    registry.add({"redo", "history", "Повторить",
                  "Повторить отменённую запись истории (или n записей).",
                  {{"n", ParamType::Integer, false, "на сколько записей", {}, "", "1"}},
                  historyKeys(), "redo()", false, {"undo", "history.list"}},
                 [](EditorSession& session, const Value& args) { return historyStep(session, args, false); });

    registry.add({"history.list", "history", "Записи истории",
                  "Записи истории текущего DF с индексами, текущей позицией и признаком изменений; запись о сохранении тоже в списке.",
                  {{"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("document", kString, "имя DF"), key("entries", kArray, "записи: [{index, time, command, kind, description, layer, modifies, params}]"),
                   key("position", kInteger, "сколько записей применено"), key("current", kInteger, "индекс текущей записи (null: в начале)"),
                   key("modified", kBoolean, "есть несохранённые изменения"), key("can_undo", kBoolean, "undo() возможен"), key("can_redo", kBoolean, "redo() возможен")},
                  "history.list()", false, {"history.goto", "undo", "redo"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Value out = doc->history.toJson();
                     out["document"] = doc->name;
                     out["modified"] = doc->modified();
                     CommandResult r = CommandResult::success(out, "записей в истории " + doc->name + ": " + std::to_string(doc->history.size()) +
                                                                    ", позиция " + std::to_string(doc->history.position()));
                     if (doc->history.canUndo()) r.next.push_back({"undo()", "отменить последнюю запись"});
                     if (doc->history.canRedo()) r.next.push_back({"redo()", "повторить"});
                     if (!doc->history.empty()) {
                         r.next.push_back({"history[\"goto\"]{index=" + std::to_string(doc->history.size() - 1) + "}", "к последней записи (в Lua: history[\"goto\"])"});
                     }
                     return r;
                 });

    const auto goTo = [](EditorSession& session, const Value& args) -> CommandResult {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     const std::int64_t index = intOr(args, "index", std::numeric_limits<std::int64_t>::min());
                     if (index == std::numeric_limits<std::int64_t>::min()) {
                         return CommandResult::failure("BAD_PARAM", "не указан index", "индексы записей: history.list()");
                     }
                     std::string error;
                     if (!session.goTo(static_cast<std::ptrdiff_t>(index), &error)) {
                         CommandResult r = CommandResult::failure("HISTORY", error, "индексы записей: history.list()");
                         r.next.push_back({"history.list()", "история"});
                         return r;
                     }
                     const std::ptrdiff_t pos = doc->history.position();
                     CommandResult r = CommandResult::success(object({{"position", pos},
                                                                       {"current", pos > 0 ? Value(pos - 1) : Value(nullptr)},
                                                                       {"modified", doc->modified()},
                                                                       {"can_undo", doc->history.canUndo()},
                                                                       {"can_redo", doc->history.canRedo()}}),
                                                              "DF " + doc->name + " приведён к позиции " + std::to_string(pos) + " в истории");
                     r.next.push_back({"history.list()", "записи истории"});
                     if (doc->history.canRedo()) r.next.push_back({"redo()", "повторить"});
                     return r;
    };
    // goto is a reserved word of Lua: there the call is history["goto"]{index=0} (or _G["goto"]{...})
    const std::string note = " В Lua goto — зарезервированное слово: пишите history[\"goto\"]{index=0}.";
    registry.add({"history.goto", "history", "Перейти к записи истории",
                  "Вернуть DF к состоянию после записи index (0 — первая запись; -1 — как было при открытии). Всё, что после index, "
                  "остаётся в истории и повторяется redo." + note,
                  {{"index", ParamType::Integer, true, "индекс записи", {}, "history.list()", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  historyKeys(), "history[\"goto\"]{index=0}", false, {"history.list", "redo", "undo"}},
                 goTo);
    registry.add({"goto", "history", "Перейти к записи истории (псевдоним history.goto)",
                  "То же, что history.goto: вернуть DF к состоянию после записи index (0 — первая запись; -1 — как было при открытии)." + note,
                  {{"index", ParamType::Integer, true, "индекс записи", {}, "history.list()", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  historyKeys(), "history[\"goto\"]{index=0}", false, {"history.list", "history.goto", "redo", "undo"}},
                 goTo);
}

void registerHelpCommands(CommandRegistry& registry)
{
    CommandRegistry* reg = &registry;

    registry.add({"hello", "help", "Приветствие",
                  "Что это, как устроен DF и API, с чего начать: готовые первые вызовы и разделы справки.",
                  {},
                  {key("name", kString, "имя программы"), key("version", kString, "версия"), key("url", kString, "адрес локального сервера (пусто: выключен)"),
                   key("what", kString, "что это"), key("df", kString, "как устроен DF"), key("how", kArray, "правила API"),
                   key("start", kArray, "первые вызовы: [{call, why}]"), key("sections", kArray, "разделы справки: [{name, title}]"),
                   key("commands", kInteger, "число команд"), key("document", kObject, "текущий DF: {name, file, modified, layers} (null: нет)", true)},
                  "hello()", false, {"help", "describe"}},
                 [reg](EditorSession& session, const Value&) { return CommandResult::success(helloJson(*reg, session), "приветствие"); });

    registry.add({"help", "help", "Справка",
                  "Справка по разделу (df, layers, widgets, params, graphics, history, help, screenshot, start, api); без аргумента — оглавление.",
                  {{"topic", ParamType::String, false, "раздел справки", {}, "help()", ""}},
                  {key("kind", kString, "toc, section или topic"), key("sections", kArray, "оглавление: [{name, title, description, commands}]", true),
                   key("commands", kArray, "раздел: [{name, summary, signature, modifies, example}]", true), key("name", kString, "имя раздела или темы", true),
                   key("title", kString, "заголовок", true), key("description", kString, "описание", true), key("steps", kArray, "тема start: [{call, why}]", true),
                   key("rules", kArray, "тема api: правила", true)},
                  "help(\"widgets\")", false, {"describe", "hello"}},
                 [reg](EditorSession& session, const Value& args) {
                     const std::string topic = stringOr(args, "topic", "");
                     if (topic.empty()) {
                         JsonArray sections;
                         for (const CommandCategory& category : reg->categories()) {
                             JsonArray commands;
                             for (const CommandSpec* spec : reg->inCategory(category.name)) commands.push_back(spec->name);
                             sections.push_back(object({{"name", category.name}, {"title", category.title}, {"description", category.description}, {"commands", commands}}));
                         }
                         sections.push_back(object({{"name", "start"}, {"title", "С чего начать"}, {"description", "Порядок первых вызовов и правила ответов API."}, {"commands", JsonArray{}}}));
                         sections.push_back(object({{"name", "api"}, {"title", "Как устроен API"}, {"description", "Вызовы из Lua и по JSON-RPC, ошибки с подсказками, история."}, {"commands", JsonArray{}}}));
                         CommandResult r = CommandResult::success(object({{"kind", "toc"}, {"sections", sections}}), "оглавление справки: help(\"раздел\")");
                         r.next.push_back({"hello{}", "приветствие и первые вызовы"});
                         r.next.push_back({"describe{}", "обзор команд, виджетов и параметров"});
                         return r;
                     }
                     if (const CommandCategory* category = reg->category(topic); category != nullptr) {
                         Value out = categoryJson(*category, *reg, session);
                         CommandResult r = CommandResult::success(out, "раздел " + category->title);
                         for (const CommandSpec* spec : reg->inCategory(category->name)) {
                             r.next.push_back({"describe(\"" + spec->name + "\")", spec->summary});
                             if (r.next.size() >= 3) break;
                         }
                         return r;
                     }
                     if (topic == "start") {
                         JsonArray steps = startCalls(session);
                         return CommandResult::success(object({{"kind", "topic"}, {"name", "start"}, {"steps", steps}}), "с чего начать");
                     }
                     if (topic == "api") {
                         JsonArray rules;
                         rules.push_back("Команда — имя с точкой и таблица аргументов (Lua: widget.add{type=\"A661_PANEL\"}); по JSON-RPC: method = имя команды, params = объект.");
                         rules.push_back("Без layer команда берёт показанный слой; показанный слой — data.shown_layer из df.current{}.");
                         rules.push_back("Ответ: {ok = true, data, message, warnings?, next = {{call, why}, ...}} или {ok = false, code, message, hint, suggest?, next?}.");
                         rules.push_back("Ключи data и их типы каждой команды перечисляет describe(\"команда\") в поле data.");
                         rules.push_back("suggest — «возможно, вы имели в виду» (до 3 имён по близости): имена команд, виджетов, параметров, ключей таблицы.");
                         rules.push_back("warnings — аргумент, который команда приняла, но не применила (x/y у типа без PosX): {param, message, correct}.");
                         rules.push_back("Ошибка интерпретатора Lua (вызов несуществующего поля, nil, неверное число аргументов) отвечает теми же полями: code, message, hint, suggest.");
                         rules.push_back("Команда без аргументов отвечает описанием (describe) вместо ошибки.");
                         rules.push_back("Изменяющие команды пишут запись в историю: undo(), redo(), history[\"goto\"]{index=...}, history.list().");
                         rules.push_back("Скрипт (eval_script, консоль) — один запуск = одна запись истории. Ошибочный запуск откатывается целиком: rolled_back = true, undone = [команды]. "
                                         "keep_changes = true оставляет правки: ответ называет history_entry и подсказку «undo() вернёт всё».");
                         rules.push_back("Песочница Lua: без os, io, require, load, debug, package; лимит инструкций (instructions в ответе), времени и памяти; файлы — только по путям из настройки [script].dirs.");
                         rules.push_back("Цвет, шрифт и стиль линии задают именем из таблицы графики или индексом: describe(\"colors\"), graphics.colors{}.");
                         return CommandResult::success(object({{"kind", "topic"}, {"name", "api"}, {"rules", rules}}), "как устроен API");
                     }
                     std::vector<std::string> names;
                     for (const CommandCategory& category : reg->categories()) names.push_back(category.name);
                     names.emplace_back("start");
                     names.emplace_back("api");
                     std::vector<std::string> suggests = closest(topic, names, 3, 45.0);
                     std::string message = "раздела справки '" + topic + "' нет";
                     if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                     CommandResult r = CommandResult::failure("NOT_FOUND", message, "оглавление: help()", suggests);
                     r.next.push_back({"help()", "оглавление справки"});
                     return r;
                 });

    registry.add({"describe", "help", "Описание",
                  "Описание команды (сигнатура, параметры, ключи data и их типы, пример), виджета или параметра (типы, допустимые "
                  "значения, диапазон supplement), раздела или таблицы графики: describe(\"colors\"), describe(\"colors.red\"). "
                  "Имена: команда (\"widget.add\"), раздел (\"widgets\"), тип виджета (\"A661_PUSH_BUTTON\"), параметр "
                  "(\"A661_PUSH_BUTTON.Visible\"). Без аргумента — обзор всех разделов. Опечатка получает подсказку.",
                  {{"name", ParamType::String, false, "имя команды, раздела, виджета, параметра или таблицы", {}, "describe()", ""}},
                  {key("kind", kString, "command, section, widget, param, table, overview"), key("name", kString, "имя", true),
                   key("category", kString, "раздел команды", true), key("section", kString, "заголовок раздела", true), key("summary", kString, "краткое описание", true),
                   key("description", kString, "подробное описание", true), key("signature", kString, "сигнатура команды", true),
                   key("params", kArray, "команда: параметры [{name, type, required, description, allowed, how_to_get, fallback}]; виджет: параметры типа", true),
                   key("data", kArray, "команда: ключи data ответа [{name, type, description, optional?}]", true), key("example", kString, "пример вызова", true),
                   key("modifies", kBoolean, "команда меняет DF", true), key("related", kArray, "связанные команды: [{name, summary, example}]", true),
                   key("commands", kArray, "раздел: [{name, summary, signature, modifies, example}]", true), key("sections", kArray, "обзор: разделы", true),
                   key("entries", kArray, "таблица графики: записи", true), key("table", kString, "имя таблицы", true), key("count", kInteger, "число записей", true)},
                  "describe(\"A661_PUSH_BUTTON\")", false, {"help", "hello"}},
                 [reg](EditorSession& session, const Value& args) {
                     const std::string name = stringOr(args, "name", "");
                     const WidgetCatalog& catalog = session.catalog();
                     if (name.empty()) {
                         Value out = commandOverview(*reg, session);
                         CommandResult r = CommandResult::success(out, "обзор: " + std::to_string(reg->all().size()) + " команд в " +
                                                                      std::to_string(reg->categories().size()) + " разделах");
                         r.next.push_back({"describe(\"widget.add\")", "пример описания команды"});
                         r.next.push_back({"describe(\"A661_PUSH_BUTTON\")", "пример описания виджета"});
                         r.next.push_back({"describe(\"colors\")", "таблица цветов"});
                         return r;
                     }
                     const Subject subject = resolve(*reg, catalog, session.definition().graphics, name);
                     switch (subject.kind) {
                     case Subject::Kind::Command: {
                         Value out = reg->describe(*subject.command);
                         out["example"] = CommandRegistry::exampleFor(*subject.command, &session);
                         JsonArray related;
                         for (const std::string& relatedName : subject.command->related) {
                             if (const CommandSpec* other = reg->find(relatedName); other != nullptr) {
                                 related.push_back(object({{"name", other->name}, {"summary", other->summary}, {"example", CommandRegistry::exampleFor(*other, &session)}}));
                             } else if (const CommandCategory* category = reg->category(relatedName); category != nullptr) {
                                 related.push_back(object({{"name", category->name}, {"summary", "раздел: " + category->title}, {"example", "help(\"" + category->name + "\")"}}));
                             }
                         }
                         out["related"] = related;
                         CommandResult r = CommandResult::success(out, subject.command->summary);
                         r.next.push_back({CommandRegistry::exampleFor(*subject.command, &session), "пример вызова"});
                         return r;
                     }
                     case Subject::Kind::Category: {
                         Value out = categoryJson(*subject.category, *reg, session);
                         CommandResult r = CommandResult::success(out, "раздел " + subject.category->title);
                         for (const CommandSpec* spec : reg->inCategory(subject.category->name)) {
                             r.next.push_back({"describe(\"" + spec->name + "\")", spec->summary});
                             if (r.next.size() >= 3) break;
                         }
                         return r;
                     }
                     case Subject::Kind::Widget: {
                         Value out = widgetJson(catalog, *subject.widget, subject.available);
                         CommandResult r = CommandResult::success(out, std::string("виджет ") + subject.widget->arincId +
                                                                  (subject.available ? "" : " (не в supplement " + std::to_string(catalog.supplement()) + ")"));
                         if (subject.widget->paramCount > 0) r.next.push_back({"describe(\"" + subject.widgetType + "." + subject.widget->params[0].name + "\")", "первый параметр"});
                         r.next.push_back({"widget.add{type=\"" + subject.widgetType + "\"}", "добавить виджет"});
                         return r;
                     }
                     case Subject::Kind::Param: {
                         Value out = paramJsonFull(*subject.param, subject.widgetType);
                         CommandResult r = CommandResult::success(out, std::string("параметр ") + subject.param->name + " виджета " + subject.widgetType);
                         r.next.push_back({"describe(\"" + subject.widgetType + "\")", "виджет целиком"});
                         r.next.push_back({stringOr(out, "example", ""), "записать параметр"});
                         if (isGraphicsIndex(*subject.param)) {
                             r.next.push_back({tableDescribeCall(*subject.param), "таблица графики параметра"});
                         }
                         return r;
                     }
                     case Subject::Kind::ParamAny: {
                         // "StyleSet" without a widget type: the first type that has it describes the parameter
                         Value out = paramJsonFull(*subject.param, subject.widgetType);
                         out["widgets"] = subject.widgetTypes;
                         out["widget_count"] = subject.widgetCount;
                         CommandResult r = CommandResult::success(out, "параметр " + std::string(subject.param->name) + ": есть у " + std::to_string(subject.widgetCount) +
                                                                   " типов (" + joinNames(subject.widgetTypes) + (subject.widgetCount > subject.widgetTypes.size() ? ", ..." : "") + ")");
                         r.next.push_back({"describe(\"" + subject.widgetType + "." + std::string(subject.param->name) + "\")", "параметр вместе с типом " + subject.widgetType});
                         r.next.push_back({stringOr(out, "example", ""), "задать параметр"});
                         if (isGraphicsIndex(*subject.param)) r.next.push_back({tableDescribeCall(*subject.param), "таблица графики параметра"});
                         return r;
                     }
                     case Subject::Kind::Table: {
                         const GraphicsTable& table = *subject.table;
                         // the call that uses an entry; empty when no widget parameter refers to the table
                         std::string example = tableUseExample(session, table);
                         Value out = tableJson(table, example);
                         CommandResult r = CommandResult::success(out, "таблица " + table.title + ": " + std::to_string(table.entries.size()));
                         if (example.empty()) {
                             // read only: the entries are asked for by name
                             // the first entry that has a name
                             std::string entryName;
                             for (const Value& e : table.entries) {
                                 if (!(entryName = stringOr(e, "name", "")).empty()) break;
                             }
                             example = "describe(\"" + table.name + (entryName.empty() ? "" : "." + entryName) + "\")";
                             r.value["example"] = example;
                             r.value["message"] = "у виджетов supplement " + std::to_string(catalog.supplement()) + " нет параметра с этой таблицей";
                             r.message += "; у виджетов supplement " + std::to_string(catalog.supplement()) + " нет параметра с этой таблицей: таблицу читают, но ни один параметр на неё не ссылается";
                             r.next.push_back({"graphics." + table.name + "{name=\"...\"}", "записи таблицы по имени"});
                         } else {
                             r.next.push_back({example, "использовать запись"});
                         }
                         if (!subject.entry.empty()) {
                             // the entry is unknown: the names of the table are suggested
                             std::vector<std::string> names;
                             for (const Value& e : table.entries) names.push_back(stringOr(e, "name", ""));
                             std::vector<std::string> suggests = closest(subject.entry, names, 3, 40.0);
                             r.suggests = suggests;
                             if (!suggests.empty()) r.message += "; записи '" + subject.entry + "' нет, возможно, вы имели в виду " + joinNames(suggests);
                         }
                         return r;
                     }
                     case Subject::Kind::TableEntry: {
                         const GraphicsTable& table = *subject.table;
                         for (const Value& e : table.entries) {
                             if (containsIgnoreCase(stringOr(e, "name", ""), subject.entry) || stringOr(e, "index", "") == subject.entry) {
                                 // the entry is the filter: the example uses exactly it
                                 GraphicsTable one = table;
                                 one.entries = JsonArray{e};
                                 std::string example = tableUseExample(session, one);
                                 Value out = e;
                                 out["kind"] = "table_entry";
                                 out["table"] = table.name;
                                 out["param"] = table.paramName;
                                 out["example"] = example;
                                 CommandResult r = CommandResult::success(out, "запись " + subject.entry + " таблицы " + table.title);
                                 if (example.empty()) {
                                     example = "graphics." + table.name + "{name=\"" + subject.entry + "\"}";
                                     r.value["example"] = example;
                                     r.message += "; у виджетов supplement " + std::to_string(catalog.supplement()) + " нет параметра с этой таблицей";
                                 }
                                 r.next.push_back({example, example.find("param.set") == std::string::npos ? "записи таблицы по имени" : "использовать запись"});
                                 return r;
                             }
                         }
                         break;
                     }
                     case Subject::Kind::None:
                         break;
                     }
                     // a parameter of a known widget that does not exist: hint at the widget's parameters
                     const std::size_t dot = name.find('.');
                     if (dot != std::string::npos && !subject.widgetType.empty()) {
                         const std::string& canonical = subject.widgetType;
                         Suggester suggester(*reg, catalog);
                         CommandResult r = paramMissing(catalog, canonical, name.substr(dot + 1), suggester.paramsOf(canonical, name.substr(dot + 1)),
                                                        "параметры типа: describe(\"" + canonical + "\")");
                         r.next.push_back({"describe(\"" + canonical + "\")", "параметры виджета"});
                         return r;
                     }
                     Suggester suggester(*reg, catalog);
                     std::vector<std::string> suggests = closest(name, describeNames(*reg, catalog), 3, 45.0);
                     std::string message = "не найдено: '" + name + "' — ни команда, ни раздел, ни виджет, ни параметр, ни таблица графики";
                     if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                     CommandResult r = CommandResult::failure("NOT_FOUND", message, "обзор: describe(); виджеты: widgets.list()", suggests);
                     r.next.push_back({"describe{}", "обзор всех разделов"});
                     r.next.push_back({"widgets.list{filter=\"" + name.substr(0, 8) + "\"}", "перечень виджетов"});
                     return r;
                 });
}

void registerScreenshotCommands(CommandRegistry& registry)
{
    registry.add({"screenshot", "screenshot", "Снимок слоя",
                  "PNG показанного (или заданного) слоя: отрисовка вне экрана. rect — прямоугольник в единицах слоя [x, y, ширина, высота] "
                  "(по умолчанию весь слой), scale — пикселей на единицу слоя. Размер ответа = ширина·scale x высота·scale "
                  "(без scale — натуральный размер холста). Шрифт при явном scale масштабируется как физический размер.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"rect", ParamType::Array, false, "[x, y, width, height] в единицах слоя (1/100 мм)", {}, "", "весь слой"},
                   {"scale", ParamType::Number, false, "пикселей на единицу слоя", {}, "", "натуральный"}},
                  {key("layer", kInteger, "слой"), key("width", kInteger, "ширина картинки в пикселях"), key("height", kInteger, "высота картинки в пикселях"),
                   key("rect", kArray, "снятый прямоугольник [x, y, ширина, высота] в единицах слоя"), key("scale", kNumber, "пикселей на единицу слоя (фактический)"),
                   key("png_base64", kString, "картинка PNG в base64"), key("data_uri", kString, "то же как data:image/png;base64,...")},
                  "screenshot{}", false, {"widgets.tree", "history.list"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     if (!session.screenshotProvider) {
                         CommandResult r = CommandResult::failure("UNAVAILABLE", "снимок недоступен: у приложения нет окна предпросмотра",
                                                                  "снимки делает открытый редактор: cxx661-editor");
                         return r;
                     }
                     ScreenshotRequest request;
                     request.layer = layer->id;
                     request.x = rectPart(at(args, "rect"), 0, "x", 0);
                     request.y = rectPart(at(args, "rect"), 1, "y", 0);
                     request.width = rectPart(at(args, "rect"), 2, "width", 0);
                     request.height = rectPart(at(args, "rect"), 3, "height", 0);
                     request.scale = numberOr(args, "scale", 0.0);
                     const Value& rect = at(args, "rect");
                     if (has(args, "rect") && ((!rect.is_array() && !rect.is_object()) || (rect.is_array() && rect.size() != 4) ||
                                               request.width < 0 || request.height < 0 || request.x < 0 || request.y < 0)) {
                         std::string message = has(args, "rect") && rect.is_array() && rect.size() != 4
                                                   ? "rect должен содержать 4 числа [x, y, ширина, высота], получено " + std::to_string(rect.size())
                                                   : "rect должен быть [x, y, ширина, высота] — неотрицательные числа в единицах слоя";
                         CommandResult r = CommandResult::failure("BAD_VALUE", message, "пример: screenshot{rect=[0, 0, 4000, 2500], scale=0.3}; размер слоя: layers.list{}");
                         r.next.push_back({"layers.list{}", "размер слоя"});
                         return r;
                     }
                     if (has(args, "scale") && (request.scale <= 0.0 || !std::isfinite(request.scale) || request.scale > 100.0)) {
                         return CommandResult::failure("BAD_VALUE", "scale должен быть положительным числом пикселей на единицу слоя (не больше 100), получено " + valueText(at(args, "scale")),
                                                       "пример: весь слой 10000 единиц в 1200 пикселей — scale=0.12");
                     }
                     std::vector<Warning> warnings;
                     std::string png;
                     int width = 0;
                     int height = 0;
                     std::string error;
                     ScreenshotRequest effective = request;
                     if (!session.screenshotProvider(effective, png, width, height, error, &warnings)) {
                         return CommandResult::failure("UNAVAILABLE", "не удалось нарисовать слой " + std::to_string(layer->id) + ": " + error,
                                                       "проверьте слой: widgets.tree{layer=" + std::to_string(layer->id) + "}");
                     }
                     const std::string encoded = base64Encode(png);
                     // the provider adjusted the rectangle/scale when it had to: the answer says what was drawn
                     if (effective.width <= 0) effective.width = layer->width - effective.x;
                     if (effective.height <= 0) effective.height = layer->height - effective.y;
                     Value out = object({{"layer", layer->id},
                                         {"width", width},
                                         {"height", height},
                                         {"rect", JsonArray{effective.x, effective.y, effective.width, effective.height}},
                                         {"png_base64", encoded},
                                         {"data_uri", "data:image/png;base64," + encoded}});
                     if (request.scale > 0.0) out["scale"] = request.scale;
                     CommandResult r = CommandResult::success(out, "снимок слоя " + std::to_string(layer->id) + ": " + std::to_string(width) + " x " + std::to_string(height) +
                                                                   " пикселей" + (effective.width > 0 ? " (прямоугольник " + std::to_string(effective.width) + " x " + std::to_string(effective.height) + ")" : ""));
                     r.warnings = std::move(warnings);
                     r.next.push_back({"widgets.tree{}", "виджеты слоя"});
                     return r;
                 });
}

} // namespace arinc661::editor
