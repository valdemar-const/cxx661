// The commands of the editor over the opened Definition File: categories, the
// df, layers and graphics groups. Every command describes itself (summary,
// typed parameters, the keys of its answer, an example); the handlers change
// the model only through the change protocol of the session (snapshot,
// history entry, notification), so the GUI, Lua and the RPC server behave
// identically and every change can be undone. The examples need no
// identifiers of a particular DF: a call without `layer` takes the shown
// layer, and a widget an example needs is created inside the example.
#include "command_helpers.h"
#include "builtin_commands.h"

namespace arinc661::editor {

using namespace commands_internal;

void registerBuiltinCommands(CommandRegistry& registry)
{
    registry.addCategory({"df", "Файл определений (DF)",
                          "Открыть, создать, сохранить и проверить Definition File. DF — XML-файл ARINC 661: a661_df → a661_layer "
                          "(идентификатор, приложение, контекст, размер в 1/100 мм) → виджеты a661_widget с параметрами."});
    registry.addCategory({"layers", "Слои",
                          "Слои DF: список, параметры, добавить, изменить, удалить. Слой — страница дисплея одного приложения. "
                          "Без layer команда берёт показанный слой."});
    registry.addCategory({"widgets", "Виджеты",
                          "Виджеты слоя: перечень типов каталога, дерево и список виджетов слоя, добавить, переместить, "
                          "переименовать, удалить, прочитать. Типы — имена ARINC 661 (A661_PUSH_BUTTON ...), перечень: widgets.list()."});
    registry.addCategory({"params", "Параметры",
                          "Параметры виджетов: прочитать, записать, перечень с типами и допустимыми значениями. Значения "
                          "проверяются по каталогу виджетов (тип, перечислители A661_*, диапазон supplement); цвет, шрифт и "
                          "стиль линии принимают имя из таблицы графики или индекс."});
    registry.addCategory({"graphics", "Графика",
                          "Таблицы графики из DefGraphics.xml (цвета, шрифты, стили линий, клиппинги, мигания, частоты): "
                          "имена и индексы, которые принимают параметры виджетов. describe(\"colors\") описывает то же."});
    registry.addCategory({"history", "История",
                          "История изменений DF: undo, redo (по одной или нескольким записям), переход к любой записи, список "
                          "записей. Один запуск скрипта — одна запись; ошибочный запуск откатывается целиком."});
    registry.addCategory({"help", "Справка",
                          "hello, help, describe: как устроен API, что делает команда, тип или параметр. Ответы с подсказками "
                          "собираются из реестра команд и каталога виджетов."});
    registry.addCategory({"screenshot", "Снимок",
                          "Снимок предпросмотра слоя (PNG) — отрисовка вне экрана: весь слой или прямоугольник, в заданном масштабе."});

    registerDfCommands(registry);
    registerLayerCommands(registry);
    registerWidgetCommands(registry);
    registerParamCommands(registry);
    registerGraphicsCommands(registry);
    registerHistoryCommands(registry);
    registerHelpCommands(registry);
    registerScreenshotCommands(registry);
}

// ---------------------------------------------------------------------------
// df
// ---------------------------------------------------------------------------

void registerDfCommands(CommandRegistry& registry)
{
    CommandRegistry* reg = &registry;

    registry.add({"df.new", "df", "Создать новый DF",
                  "Новый Definition File с одним слоем «Default» (слой 10000 x 10000 с панелью). Имя по умолчанию — Default, "
                  "Default_1, ... Файл создаётся при первом сохранении (df.save{path=...}). Открывается как новая вкладка редактора "
                  "и становится текущим. История изменений начинается заново.",
                  {{"name", ParamType::String, false, "имя DF (необязательно)", {}, "", "\"Default\""}},
                  documentKeys(), "df.new{}", false, {"df.open", "df.save", "layer.add"}},
                 [](EditorSession& session, const Value& args) {
                     std::string error;
                     Document* doc = session.newDocument(stringOr(args, "name", ""), &error);
                     if (doc == nullptr) return CommandResult::failure("BAD_VALUE", error, "перечень открытых DF: df.list()");
                     Value out = doc->toJson();
                     out["file"] = nullptr;
                     CommandResult r = CommandResult::success(out, "создан DF " + doc->name + " со слоем " + std::to_string(doc->shownLayer));
                     r.next.push_back({"widget.add{type=\"A661_PUSH_BUTTON\"}", "добавить виджет в показанный слой"});
                     r.next.push_back({"df.save{path=\"" + doc->name + ".xml\"}", "сохранить"});
                     return r;
                 });

    registry.add({"df.open", "df", "Открыть DF",
                  "Открыть Definition File (XML) из файла. Путь относительный — от корня приложения. Уже открытый файл становится "
                  "текущим. История изменений начинается заново. Файл должен лежать в разрешённом каталоге (настройки [script].dirs).",
                  {{"path", ParamType::String, true, "путь к файлу DF", {}, "", "\"sampleFiles/ARINC_WidgetSet1.xml\""}},
                  [&] {
                      std::vector<ResultKey> keys = documentKeys();
                      keys.push_back(key("layer_details", kArray, "слои: [{id, name, appli_id, context, width, height, widgets, visible, active}]"));
                      return keys;
                  }(),
                  "df.open{path=\"sampleFiles/ARINC_WidgetSet1.xml\"}", false, {"df.list", "df.save", "layers.list"}},
                 [](EditorSession& session, const Value& args) {
                     std::string error;
                     Document* doc = session.openDocument(stringOr(args, "path", ""), &error);
                     if (doc == nullptr) {
                         CommandResult r = CommandResult::failure(error.find("вне разрешённых") != std::string::npos ? "FORBIDDEN" : "NOT_FOUND", error,
                                                                   "перечень открытых DF: df.list()");
                         r.next.push_back({"df.list{}", "открытые DF"});
                         return r;
                     }
                     Value out = doc->toJson();
                     JsonArray layers;
                     for (const Layer* layer : session.layers(*doc)) layers.push_back(layerSummary(*layer, widgetCount(*layer)));
                     out["layer_details"] = layers;
                     CommandResult r = CommandResult::success(out, "открыт DF " + doc->name + ": " + std::to_string(layers.size()) + " слой(я)");
                     r.next.push_back({"layers.list{}", "слои DF"});
                     r.next.push_back({"widgets.tree{}", "дерево виджетов показанного слоя " + std::to_string(doc->shownLayer)});
                     return r;
                 });

    registry.add({"df.save", "df", "Сохранить DF",
                  "Записать DF в файл (свой файл или path). Новый DF получает имя файла. Запись о сохранении появляется в истории; "
                  "после сохранения DF считается неизменённым.",
                  {{"path", ParamType::String, false, "путь (необязательно; сохранить как)", {}, "", "\"out/DF.xml\""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("document", kString, "имя DF"), key("file", kString, "файл, куда записано"), key("modified", kBoolean, "остались ли несохранённые изменения")},
                  "df.save{path=\"out/DF.xml\"}", false, {"df.open", "history.list"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     std::string error;
                     const std::filesystem::path path(stringOr(args, "path", ""));
                     if (!session.saveDocument(*doc, path, &error)) {
                         CommandResult r = CommandResult::failure(error.find("вне разрешённых") != std::string::npos ? "FORBIDDEN" : "IO_ERROR", error);
                         r.next.push_back({"df.list{}", "открытые DF"});
                         return r;
                     }
                     CommandResult r = CommandResult::success(object({{"document", doc->name}, {"file", doc->file.string()}, {"modified", doc->modified()}}),
                                                              "сохранён DF " + doc->name + " в " + doc->file.string());
                     r.next.push_back({"history.list{}", "запись о сохранении в истории"});
                     return r;
                 });

    registry.add({"df.close", "df", "Закрыть DF",
                  "Закрыть DF (вкладку редактора). Изменённый DF закрывается только с force=true (сначала сохраните: df.save).",
                  {{"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""},
                   {"force", ParamType::Boolean, false, "закрыть без сохранения", {}, "", "false"}},
                  {key("closed", kString, "имя закрытого DF")},
                  "df.close{}", false, {"df.list", "df.save"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     const std::string name = doc->name;
                     std::string error;
                     if (!session.closeDocument(*doc, boolOr(args, "force", false), &error)) {
                         CommandResult r = CommandResult::failure("BAD_VALUE", error);
                         r.next.push_back({"df.save{}", "сохранить перед закрытием"});
                         return r;
                     }
                     return CommandResult::success(object({{"closed", name}}), "закрыт DF " + name);
                 });

    registry.add({"df.list", "df", "Открытые DF",
                  "Перечень открытых Definition Files со слоями и признаком изменений; текущий помечен.",
                  {},
                  {key("documents", kArray, "открытые DF: [{name, file, current, modified, layers, history_position}]")},
                  "df.list{}", false, {"df.current", "df.open"}},
                 [](EditorSession& session, const Value&) {
                     JsonArray docs;
                     for (const auto& doc : session.documents()) {
                         docs.push_back(object({{"name", doc->name},
                                                {"file", doc->file.empty() ? Value(nullptr) : Value(doc->file.string())},
                                                {"current", doc.get() == session.current()},
                                                {"modified", doc->modified()},
                                                {"layers", doc->layerIds.size()},
                                                {"history_position", doc->history.position()}}));
                     }
                     if (docs.empty()) {
                         CommandResult r = CommandResult::success(object({{"documents", docs}}), "открытых DF нет");
                         r.next.push_back({"df.open{path=\"sampleFiles/ARINC_WidgetSet1.xml\"}", "открыть образец"});
                         r.next.push_back({"df.new{}", "новый DF"});
                         return r;
                     }
                     return CommandResult::success(object({{"documents", docs}}), "открыто DF: " + std::to_string(docs.size()));
                 });

    registry.add({"df.current", "df", "Текущий DF",
                  "Текущий DF: имя, файл, слои, показанный слой, позиция в истории и признак изменений.",
                  {},
                  [&] {
                      std::vector<ResultKey> keys = documentKeys();
                      keys.push_back(key("current", kBoolean, "всегда true"));
                      keys.push_back(key("layer_details", kArray, "слои: [{id, name, appli_id, context, width, height, widgets, visible, active}]"));
                      return keys;
                  }(),
                  "df.current{}", false, {"df.list", "layers.list"}},
                 [](EditorSession& session, const Value&) {
                     Document* doc = session.current();
                     if (doc == nullptr) {
                         CommandResult r = CommandResult::failure("NO_DOCUMENT", "нет открытого DF", "создайте DF (df.new{}) или откройте файл (df.open{path=...})");
                         r.next.push_back({"df.new{}", "новый DF"});
                         return r;
                     }
                     Value out = doc->toJson();
                     out["current"] = true;
                     JsonArray layers;
                     for (const Layer* layer : session.layers(*doc)) layers.push_back(layerSummary(*layer, widgetCount(*layer)));
                     out["layer_details"] = layers;
                     return CommandResult::success(out, "текущий DF: " + doc->name);
                 });

    registry.add({"df.validate", "df", "Проверить DF",
                  "Проверка DF по каталогу виджетов: неизвестные типы, неизвестные параметры, значения не по типу, повторяющиеся "
                  "идентификаторы, виджет вне контейнера. Ошибки — то, что CDS не примет; предупреждения — то, что стоит проверить.",
                  {{"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("ok", kBoolean, "ошибок нет"), key("document", kString, "имя DF"), key("layers", kInteger, "число слоёв"),
                   key("widgets", kInteger, "число виджетов"), key("errors", kArray, "ошибки: [{layer, widget, param?, message, suggest?}]"),
                   key("warnings", kArray, "предупреждения: [{layer, widget, param, message, suggest}]")},
                  "df.validate{}", false, {"df.save", "describe"}},
                 [reg](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     const WidgetCatalog& catalog = session.catalog();
                     Suggester suggester(*reg, catalog);
                     JsonArray errors;
                     JsonArray warnings;
                     std::size_t widgets = 0;
                     for (const Layer* layer : session.layers(*doc)) {
                         std::set<WidgetId> ids;
                         layer->walkWidgets([&](const Widget& w) {
                             ++widgets;
                             const catalog::WidgetDef* def = catalog.find(w.type);
                             if (def == nullptr) {
                                 std::string hint = "тип не входит в supplement " + std::to_string(catalog.supplement());
                                 for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
                                     const catalog::WidgetDef& raw = catalog::widgets[i];
                                     if (std::string_view(raw.arincId) == w.type) {
                                         hint += " (есть в каталоге с supplement " + std::to_string(raw.suppMin) + " до " + std::to_string(raw.suppMax) + ")";
                                     }
                                 }
                                 std::vector<std::string> suggests = suggester.widgetTypes(w.type);
                                 if (!suggests.empty()) hint += "; возможно, вы имели в виду " + joinNames(suggests);
                                 errors.push_back(object({{"layer", layer->id}, {"widget", w.id}, {"message", "неизвестный тип виджета " + w.type + ": " + hint}, {"suggest", suggests}}));
                                 return true;
                             }
                             if (!ids.insert(w.id).second) {
                                 errors.push_back(object({{"layer", layer->id}, {"widget", w.id}, {"message", "повторяющийся идентификатор виджета " + std::to_string(w.id)}}));
                             }
                             if (w.parent != nullptr && !catalog.isContainer(w.parent->type)) {
                                 errors.push_back(object({{"layer", layer->id}, {"widget", w.id}, {"message", "родитель " + w.parent->name + " не контейнер (" + w.parent->type + ")"}}));
                             }
                             for (const Prop& p : w.props) {
                                 const catalog::ParamDef* pdef = catalog.findParam(w.type, p.name);
                                 if (pdef == nullptr) {
                                     if (p.name == "WidgetIdent") continue;
                                     std::vector<std::string> suggests = suggester.paramsOf(w.type, p.name);
                                     warnings.push_back(object({{"layer", layer->id}, {"widget", w.id}, {"param", p.name}, {"suggest", suggests},
                                                                {"message", "неизвестный параметр " + p.name + " (сохраняется как текст)"}}));
                                 } else if (p.value.empty() && pdef->type != catalog::WireType::Void) {
                                     errors.push_back(object({{"layer", layer->id}, {"widget", w.id}, {"param", p.name},
                                                              {"message", "значение '" + p.raw + "' не разбирается как " + std::string(displayType(*pdef))}}));
                                 }
                             }
                             return true;
                         });
                     }
                     const bool ok = errors.empty();
                     CommandResult r = CommandResult::success(object({{"ok", ok}, {"document", doc->name}, {"layers", doc->layerIds.size()}, {"widgets", widgets},
                                                                      {"errors", errors}, {"warnings", warnings}}),
                                                              ok ? "ошибок нет" : "найдено ошибок: " + std::to_string(errors.size()));
                     if (!ok) r.next.push_back({"describe(\"A661_PUSH_BUTTON\")", "тип виджета и его параметры"});
                     r.next.push_back({"df.save{}", "сохранить"});
                     return r;
                 });
}

// ---------------------------------------------------------------------------
// layers
// ---------------------------------------------------------------------------

void registerLayerCommands(CommandRegistry& registry)
{
    registry.add({"layers.list", "layers", "Слои DF",
                  "Слои DF: идентификатор, имя, приложение, контекст, размер (1/100 мм), число виджетов.",
                  {{"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("document", kString, "имя DF"), key("layers", kArray, "слои: [{id, name, appli_id, context, width, height, widgets, visible, active}]")},
                  "layers.list{}", false, {"layer.get", "widgets.tree"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     JsonArray layers;
                     for (const Layer* layer : session.layers(*doc)) layers.push_back(layerSummary(*layer, widgetCount(*layer)));
                     CommandResult r = CommandResult::success(object({{"document", doc->name}, {"layers", layers}}),
                                                              "слоёв в DF " + doc->name + ": " + std::to_string(layers.size()));
                     if (!layers.empty()) r.next.push_back({"widgets.tree{}", "дерево виджетов показанного слоя"});
                     return r;
                 });

    registry.add({"layer.get", "layers", "Слой",
                  "Параметры слоя (LayerId, ContextNumber, Width, Height, ...) и число виджетов.",
                  {{"layer", ParamType::Integer, false, "идентификатор слоя", {}, "layers.list()", "показанный слой"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  [&] {
                      std::vector<ResultKey> keys = layerSummaryKeys();
                      keys.push_back(key("params", kArray, "параметры слоя из DF: [{name, raw}]"));
                      return keys;
                  }(),
                  "layer.get{}", false, {"layers.list", "layer.set"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Value out = layerSummary(*layer, widgetCount(*layer));
                     JsonArray params;
                     for (const Prop& p : layer->props) params.push_back(object({{"name", p.name}, {"raw", p.raw}}));
                     out["params"] = params;
                     return CommandResult::success(out, "слой " + std::to_string(layer->id) + " (" + layer->name + ")");
                 });

    registry.add({"layer.add", "layers", "Добавить слой",
                  "Новый слой в DF: имя (по умолчанию Default, Default_1, ...), размер, приложение, контекст. Идентификатор слоя — "
                  "первый свободный. Слой получает панель на всю площадь и становится показанным.",
                  {{"name", ParamType::String, false, "имя слоя", {}, "", "\"Layer2\""},
                   {"width", ParamType::Integer, false, "ширина, 1/100 мм", {}, "", "10000"},
                   {"height", ParamType::Integer, false, "высота, 1/100 мм", {}, "", "10000"},
                   {"appli_id", ParamType::Integer, false, "приложение (ApplicationId)", {}, "", "1"},
                   {"context", ParamType::Integer, false, "номер контекста", {}, "", "0"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "идентификатор нового слоя"), key("name", kString, "имя"), key("width", kInteger, "ширина, 1/100 мм"),
                   key("height", kInteger, "высота, 1/100 мм")},
                  "layer.add{name=\"Layer2\"}", true, {"layers.list", "layer.delete", "widget.add"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     std::string name = stringOr(args, "name", "");
                     if (name.empty()) {
                         name = "Default";
                         for (int i = 1;; ++i) {
                             bool taken = false;
                             for (const Layer* layer : session.layers(*doc)) taken = taken || layer->name == name;
                             if (!taken) break;
                             name = "Default_" + std::to_string(i);
                         }
                     }
                     const LayerId id = session.freeLayerId();
                     session.beginChange("layer.add", "добавлен слой " + std::to_string(id) + " (" + name + ")", args, *doc, id);
                     Layer layer = CdsDefinition::makeLayer(session.catalog(), id, name, static_cast<AppliId>(intOr(args, "appli_id", 1)));
                     layer.width = intOr(args, "width", 10000);
                     layer.height = intOr(args, "height", 10000);
                     layer.context = static_cast<ContextId>(intOr(args, "context", 0));
                     layer.file = doc->file;
                     layer.dfName = doc->name;
                     session.definition().layers.push_back(std::move(layer));
                     session.definition().fixParents();
                     doc->layerIds.insert(id);
                     doc->shownLayer = id;
                     session.commitChange();
                     session.notify(ChangeNotice::Kind::LayersChanged, doc, id);
                     CommandResult r = CommandResult::success(object({{"layer", id}, {"name", name}, {"width", intOr(args, "width", 10000)},
                                                                      {"height", intOr(args, "height", 10000)}}),
                                                              "добавлен слой " + std::to_string(id) + " (" + name + ")");
                     r.next.push_back({"widget.add{layer=" + std::to_string(id) + ", type=\"A661_PANEL\"}", "виджет в новый слой"});
                     return r;
                 });

    registry.add({"layer.delete", "layers", "Удалить слой",
                  "Удалить слой вместе с виджетами. Последний слой DF удалить нельзя.",
                  {{"layer", ParamType::Integer, false, "идентификатор слоя", {}, "layers.list()", "показанный слой"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("deleted", kInteger, "идентификатор удалённого слоя")},
                  "local r = layer.add{name=\"Temp\"}\nlayer.delete{layer=r.data.layer}", true, {"layers.list", "layer.add"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     if (doc->layerIds.size() <= 1) {
                         return CommandResult::failure("BAD_VALUE", "слой " + std::to_string(layer->id) + " — единственный в DF, удалить его нельзя",
                                                       "добавьте другой слой: layer.add{}");
                     }
                     const LayerId id = layer->id;
                     const std::string name = layer->name;
                     session.beginChange("layer.delete", "удалён слой " + std::to_string(id) + " (" + name + ")", args, *doc, id);
                     std::erase_if(session.definition().layers, [id](const Layer& l) { return l.id == id; });
                     session.definition().fixParents();
                     doc->layerIds.erase(id);
                     doc->shownLayer = doc->layerIds.empty() ? 0 : *doc->layerIds.begin();
                     session.commitChange();
                     session.notify(ChangeNotice::Kind::LayersChanged, doc);
                     return CommandResult::success(object({{"deleted", id}}), "удалён слой " + std::to_string(id) + " (" + name + ")");
                 });

    registry.add({"layer.set", "layers", "Изменить слой",
                  "Изменить имя, размер, приложение или контекст слоя.",
                  {{"layer", ParamType::Integer, false, "идентификатор слоя", {}, "layers.list()", "показанный слой"},
                   {"name", ParamType::String, false, "новое имя", {}, "", "\"Main\""},
                   {"width", ParamType::Integer, false, "ширина, 1/100 мм", {}, "", "10000"},
                   {"height", ParamType::Integer, false, "высота, 1/100 мм", {}, "", "10000"},
                   {"appli_id", ParamType::Integer, false, "приложение", {}, "", "1"},
                   {"context", ParamType::Integer, false, "номер контекста", {}, "", "0"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  layerSummaryKeys(), "layer.set{name=\"Main\"}", true, {"layer.get", "layers.list"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     if (!has(args, "name") && !has(args, "width") && !has(args, "height") && !has(args, "appli_id") && !has(args, "context")) {
                         return CommandResult::failure("BAD_PARAM", "нечего изменять: укажите name, width, height, appli_id или context",
                                                       "параметры слоя: layer.get{layer=" + std::to_string(layer->id) + "}");
                     }
                     // a layer without area cannot be drawn: its size stays positive
                     for (const char* key : {"width", "height"}) {
                         if (has(args, key) && intOr(args, key, 1) < 1) {
                             CommandResult bad = CommandResult::failure("BAD_VALUE", std::string("размер слоя (") + key + ") должен быть больше 0",
                                                                         "пример: layer.set{" + std::string(key) + "=10000}");
                             bad.next.push_back({"layer.get{layer=" + std::to_string(layer->id) + "}", "параметры слоя"});
                             return bad;
                         }
                     }
                     session.beginChange("layer.set", "изменён слой " + std::to_string(layer->id), args, *doc, layer->id);
                     if (has(args, "name")) layer->name = stringOr(args, "name", layer->name);
                     if (has(args, "width")) layer->width = intOr(args, "width", layer->width);
                     if (has(args, "height")) layer->height = intOr(args, "height", layer->height);
                     if (has(args, "appli_id")) layer->appliId = static_cast<AppliId>(intOr(args, "appli_id", 1));
                     if (has(args, "context")) layer->context = static_cast<ContextId>(intOr(args, "context", 0));
                     session.commitChange();
                     session.notify(ChangeNotice::Kind::LayersChanged, doc, layer->id);
                     return CommandResult::success(layerSummary(*layer, widgetCount(*layer)), "изменён слой " + std::to_string(layer->id));
                 });
}

// ---------------------------------------------------------------------------
// graphics
// ---------------------------------------------------------------------------

void registerGraphicsCommands(CommandRegistry& registry)
{
    const auto add = [&](const char* name, const char* summary, const char* description, const char* paramDescription) {
        const std::string command = std::string("graphics.") + name;
        registry.add({command, "graphics", summary, description,
                      {{"name", ParamType::String, false, paramDescription, {}, "", "вся таблица"}},
                      {key("table", kString, "имя таблицы"), key("count", kInteger, "число записей"), key("default", kInteger, "индекс по умолчанию", true),
                       key("entries", kArray, "записи таблицы: [{index, name, ...}]")},
                      command + "{}", false, {"describe", "param.set"}},
                     [name](EditorSession& session, const Value& args) {
                         const std::string filter = stringOr(args, "name", "");
                         const std::optional<GraphicsTable> table = graphicsTable(session.definition().graphics, name, filter);
                         if (!table.has_value()) {
                             return CommandResult::failure("NOT_FOUND", "таблицы '" + std::string(name) + "' нет в графике", "таблицы: describe(\"colors\"), describe(\"fonts\"), describe(\"line_styles\")");
                         }
                         Value out = object({{"table", table->name}, {"count", table->entries.size()}, {"entries", table->entries}});
                         if (table->defaultIndex != 0) out["default"] = table->defaultIndex;
                         CommandResult r = CommandResult::success(out, "записей в таблице " + table->title + ": " + std::to_string(table->entries.size()) +
                                                                      (filter.empty() ? "" : " (фильтр \"" + filter + "\")"));
                         if (!table->entries.empty() && !filter.empty()) {
                             const std::string use = tableUseExample(session, *table);
                             if (!use.empty()) r.next.push_back({use, "использовать запись"});
                         } else if (table->entries.empty()) {
                             std::vector<std::string> names;
                             const GraphicsTable all = *graphicsTable(session.definition().graphics, name);
                             for (const Value& e : all.entries) names.push_back(stringOr(e, "name", ""));
                             std::vector<std::string> suggests = closest(filter, names, 3, 40.0);
                             if (!suggests.empty()) {
                                 r.suggests = suggests;
                                 r.message += "; возможно, вы имели в виду " + joinNames(suggests);
                             }
                         }
                         r.next.push_back({"param.set{widget=1, name=\"ColorIndex\", value=\"" + (filter.empty() ? "red" : filter.substr(0, 8)) + "\"}", "задать цвет по имени"});
                         return r;
                     });
    };
    add("colors", "Цвета", "Таблица цветов из DefGraphics.xml: имя, индекс, RGB. Параметры ColorIndex и FillIndex принимают имя или индекс; "
                           "params.list возвращает оба значения.", "имя или индекс цвета (необязательно)");
    add("fonts", "Шрифты", "Таблица шрифтов из DefGraphics.xml: имя, индекс, размер в пунктах, начертание, семейство. Параметр Font принимает имя или индекс.",
        "имя или индекс шрифта (необязательно)");
    add("line_styles", "Стили линий", "Таблица стилей линий из DefGraphics.xml (LineStyleIndex): имя, индекс, толщина, штрих.",
        "имя или индекс стиля (необязательно)");
    add("clippings", "Клиппинги", "Таблица клиппингов из DefGraphics.xml: имя, индекс, путь.", "имя или индекс клиппинга (необязательно)");
    add("blinkings", "Мигания", "Таблица миганий из DefGraphics.xml: имя, индекс, схема (мс).", "имя или индекс мигания (необязательно)");
    add("frequencies", "Частоты", "Таблица частот анимации из DefGraphics.xml: имя, индекс, задержка (мс).", "имя или индекс частоты (необязательно)");
}

} // namespace arinc661::editor
