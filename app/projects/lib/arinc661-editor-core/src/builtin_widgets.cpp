// The widgets and params commands of the editor (see builtin_commands.cpp).
#include <algorithm>

#include "command_helpers.h"
#include "builtin_commands.h"

namespace arinc661::editor {

using namespace commands_internal;

// ---------------------------------------------------------------------------
// widgets
// ---------------------------------------------------------------------------

void registerWidgetCommands(CommandRegistry& registry)
{
    CommandRegistry* reg = &registry;

    registry.add({"widgets.list", "widgets", "Перечень виджетов",
                  "Без layer — типы виджетов каталога ARINC 661 (имя, категория, контейнер, supplement, число параметров) с "
                  "нечётким фильтром filter и отбором по категории (container, interactive, graphic, map, misc). С layer — "
                  "виджеты слоя списком (id, имя, тип, родитель, позиция, размер).",
                  {{"layer", ParamType::Integer, false, "слой: перечень виджетов слоя", {}, "layers.list()", "каталог"},
                   {"filter", ParamType::String, false, "подстрока или похожее имя", {}, "", "\"PUSH\""},
                   {"category", ParamType::String, false, "категория типов", {"container", "interactive", "graphic", "map", "misc"}, "", ""}},
                  "widgets.list{filter=\"PUSH\"}", false, {"describe", "widgets.tree", "widget.add"}},
                 [reg](EditorSession& session, const Value& args) {
                     const WidgetCatalog& catalog = session.catalog();
                     const std::string filter = stringOr(args, "filter", "");
                     if (has(args, "layer")) {
                         CommandResult failure;
                         Document* doc = documentOf(session, args, &failure);
                         if (doc == nullptr) return failure;
                         Layer* layer = layerOf(session, *doc, args, &failure);
                         if (layer == nullptr) return failure;
                         JsonArray out;
                         layer->walkWidgets([&](const Widget& w) {
                             if (!filter.empty() && !containsIgnoreCase(w.name, filter) && !containsIgnoreCase(w.type, filter) &&
                                 std::to_string(w.id) != filter) {
                                 return true;
                             }
                             out.push_back(widgetSummary(*layer, w));
                             return true;
                         });
                         return CommandResult::success(object({{"layer", layer->id}, {"widgets", out}}), "виджетов: " + std::to_string(out.size()));
                     }
                     const std::string category = stringOr(args, "category", "");
                     Suggester suggester(*reg, catalog);
                     // types close to the filter (the caller may misspell the name)
                     const std::vector<std::string> near = filter.empty() ? std::vector<std::string>{} : suggester.widgetTypes(filter, 50);
                     JsonArray out;
                     for (const catalog::WidgetDef* def : catalog.widgets()) {
                         if (!category.empty() && categoryName(def->category) != category) continue;
                         if (!filter.empty() && !containsIgnoreCase(def->arincId, filter) &&
                             std::find(near.begin(), near.end(), std::string(def->arincId)) == near.end()) {
                             continue;
                         }
                         out.push_back(object({{"name", def->arincId},
                                               {"category", categoryName(def->category)},
                                               {"category_title", categoryTitle(def->category)},
                                               {"container", def->container},
                                               {"supplement", object({{"min", def->suppMin}, {"max", def->suppMax}})},
                                               {"params", def->paramCount},
                                               {"default_name", camelCase(def->arincId)}}));
                     }
                     CommandResult r = CommandResult::success(object({{"types", out}}), "типов виджетов: " + std::to_string(out.size()) +
                                                                                       (filter.empty() ? "" : " (фильтр \"" + filter + "\")"));
                     if (out.empty() && !filter.empty()) {
                         std::vector<std::string> suggests = suggester.widgetTypes(filter, 3);
                         if (!suggests.empty()) {
                             r.suggests = suggests;
                             r.message += "; возможно, вы имели в виду " + joinNames(suggests);
                         }
                         r.next.push_back({"widgets.list{filter=\"" + filter.substr(0, 4) + "\"}", "более короткий фильтр"});
                     } else if (!out.empty()) {
                         r.next.push_back({"describe(\"" + std::string(at(out.front(), "name").get<std::string>()) + "\")", "описание первого типа"});
                     }
                     return r;
                 });

    registry.add({"widgets.tree", "widgets", "Дерево виджетов слоя",
                  "Виджеты слоя в виде дерева (id, имя, тип, родитель, позиция, размер, дети).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  "widgets.tree{layer=1}", false, {"widget.get", "widget.add"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     JsonArray tree;
                     for (const Widget& w : layer->widgets) tree.push_back(widgetTree(*layer, w));
                     CommandResult r = CommandResult::success(object({{"layer", layer->id}, {"layer_name", layer->name}, {"name", doc->name}, {"widgets", tree}}),
                                                              "виджетов в слое " + std::to_string(layer->id) + ": " + std::to_string(widgetCount(*layer)));
                     if (!tree.empty()) r.next.push_back({"widget.get{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(layer->widgets.front().id) + "}", "первый виджет слоя"});
                     return r;
                 });

    registry.add({"widget.get", "widgets", "Виджет",
                  "Виджет со всеми параметрами (имя, текст из DF, разобранное значение, тип по каталогу).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  "widget.get{layer=1, widget=1}", false, {"params.list", "param.set", "widget.add"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     Value out = widgetSummary(*layer, *widget);
                     JsonArray params;
                     for (const Prop& p : widget->props) params.push_back(paramJson(*widget, p, session.catalog()));
                     out["params"] = params;
                     CommandResult r = CommandResult::success(out, "виджет " + std::to_string(widget->id) + " (" + widget->type + ")");
                     r.next.push_back({"param.set{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + ", name=\"PosX\", value=2000}",
                                       "изменить параметр"});
                     r.next.push_back({"describe(\"" + widget->type + "\")", "описание типа"});
                     return r;
                 });

    registry.add({"widget.add", "widgets", "Добавить виджет",
                  "Виджет типа type в слой (или в контейнер parent) перед/после виджета before/after либо в конец списка. "
                  "Идентификатор — первый свободный (или id), имя — от типа (pushButton, pushButton_1 ...) или name. Позиция x, y "
                  "по умолчанию 500,500 (или под соседом). params — начальные значения параметров; значения проверяются по каталогу.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"type", ParamType::String, true, "тип виджета (имя ARINC 661)", {}, "widgets.list()", ""},
                   {"parent", ParamType::Integer, false, "контейнер (id виджета); по умолчанию — корень слоя", {}, "widgets.tree{layer=1}", ""},
                   {"before", ParamType::Integer, false, "вставить перед этим виджетом", {}, "widgets.tree{layer=1}", ""},
                   {"after", ParamType::Integer, false, "вставить после этого виджета", {}, "widgets.tree{layer=1}", ""},
                   {"x", ParamType::Integer, false, "PosX, 1/100 мм", {}, "", "500"},
                   {"y", ParamType::Integer, false, "PosY, 1/100 мм", {}, "", "500"},
                   {"name", ParamType::String, false, "имя виджета", {}, "", "\"button1\""},
                   {"id", ParamType::Integer, false, "идентификатор (по умолчанию первый свободный)", {}, "", ""},
                   {"params", ParamType::Object, false, "начальные значения параметров", {}, "describe(\"A661_PUSH_BUTTON\")", ""}},
                  "widget.add{layer=1, type=\"A661_PUSH_BUTTON\"}", true, {"param.set", "widget.move", "widget.delete", "describe"}},
                 [reg](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     const std::string type = stringOr(args, "type", "");
                     if (!session.catalog().exists(type)) {
                         Suggester suggester(*reg, session.catalog());
                         const std::string needle = type.empty() ? std::string("A661_") : type;
                         std::vector<std::string> suggests = type.empty() ? std::vector<std::string>{} : suggester.widgetTypes(type);
                         if (suggests.empty()) suggests = suggester.widgetTypesContaining(type, 3);
                         std::string message = "типа виджета '" + type + "' нет в каталоге (supplement " + std::to_string(session.catalog().supplement()) + ")";
                         if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                         CommandResult r = CommandResult::failure("NOT_FOUND", message, "перечень виджетов: widgets.list{filter=\"" + needle + "\"}", suggests);
                         r.next.push_back({"widgets.list{filter=\"" + needle + "\"}", "перечень виджетов"});
                         r.next.push_back({"describe(\"A661_PUSH_BUTTON\")", "пример описания типа"});
                         return r;
                     }
                     Widget* parent = nullptr;
                     if (has(args, "parent")) {
                         const WidgetId parentId = static_cast<WidgetId>(intOr(args, "parent", 0));
                         parent = layer->findWidget(parentId);
                         if (parent == nullptr) {
                             CommandResult r = CommandResult::failure("NOT_FOUND", "контейнера " + std::to_string(parentId) + " нет в слое " + std::to_string(layer->id),
                                                                      "дерево виджетов слоя: widgets.tree{layer=" + std::to_string(layer->id) + "}");
                             r.next.push_back({"widgets.tree{layer=" + std::to_string(layer->id) + "}", "виджеты слоя"});
                             return r;
                         }
                         if (!session.catalog().isContainer(parent->type)) {
                             return CommandResult::failure("BAD_VALUE", "виджет " + std::to_string(parentId) + " (" + parent->type + ") не контейнер",
                                                           "контейнеры: widgets.list{category=\"container\"}");
                         }
                     }
                     const auto sibling = [&](const char* key) -> Widget* {
                         if (!has(args, key)) return nullptr;
                         return layer->findWidget(static_cast<WidgetId>(intOr(args, key, 0)));
                     };
                     Widget* before = sibling("before");
                     Widget* after = sibling("after");
                     for (const Widget* s : {static_cast<const Widget*>(before), static_cast<const Widget*>(after)}) {
                         if (s != nullptr && s->parent != parent) {
                             return CommandResult::failure("BAD_VALUE", "виджет " + std::to_string(s->id) + " лежит не в том контейнере, что и новый",
                                                           "соседи контейнера: widgets.tree{layer=" + std::to_string(layer->id) + "}");
                         }
                     }
                     WidgetId id = has(args, "id") ? static_cast<WidgetId>(intOr(args, "id", 0)) : session.freeWidgetId(*layer);
                     if (id == 0 || layer->findWidget(id) != nullptr) {
                         return CommandResult::failure("BAD_VALUE", "идентификатор " + std::to_string(id) + " занят (или 0)",
                                                       "свободный идентификатор: " + std::to_string(session.freeWidgetId(*layer)));
                     }
                     const std::string name = has(args, "name") ? stringOr(args, "name", "") : session.freeWidgetName(*layer, type);
                     session.beginChange("widget.add", "добавлен виджет " + std::to_string(id) + " (" + name + ", " + type + ") в слой " + std::to_string(layer->id),
                                         args, *doc, layer->id);
                     Widget widget = makeWidget(session.catalog(), type, id, name);
                     std::int64_t x = intOr(args, "x", 500);
                     std::int64_t y = intOr(args, "y", 500);
                     if (!has(args, "x") && !has(args, "y") && before != nullptr) {
                         x = before->posX();
                         y = before->posY() + before->sizeY() + 100;
                     } else if (!has(args, "x") && !has(args, "y") && after != nullptr) {
                         x = after->posX();
                         y = after->posY() + after->sizeY() + 100;
                     }
                     if (widget.find("PosX") != nullptr) widget.setFromText("PosX", std::to_string(x), session.catalog());
                     if (widget.find("PosY") != nullptr) widget.setFromText("PosY", std::to_string(y), session.catalog());
                     if (auto bad = applyParams(widget, at(args, "params"), session.definition()); bad.has_value()) {
                         session.rollbackChange();
                         return *bad;
                     }
                     std::vector<Widget>& list = parent != nullptr ? parent->children : layer->widgets;
                     auto it = list.end();
                     const Widget* anchor = before != nullptr ? before : after;
                     if (anchor != nullptr) {
                         it = std::find_if(list.begin(), list.end(), [anchor](const Widget& w) { return w.id == anchor->id; });
                         if (after != nullptr && it != list.end()) ++it;
                     }
                     list.insert(it, std::move(widget));
                     layer->fixParents();
                     if (session.commitChange() < 0 && !session.inScript()) {
                         return CommandResult::success(widgetSummary(*layer, *layer->findWidget(id)), "виджет уже существует");
                     }
                     session.notify(ChangeNotice::Kind::WidgetsChanged, doc, layer->id, id);
                     CommandResult r = CommandResult::success(widgetSummary(*layer, *layer->findWidget(id)),
                                                              "добавлен виджет " + name + " (" + std::to_string(id) + ", " + type + ") в слой " + std::to_string(layer->id));
                     const std::string ref = "layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(id);
                     if (session.catalog().findParam(type, "LabelString") != nullptr) {
                         r.next.push_back({"param.set{" + ref + ", name=\"LabelString\", value=\"Привет\"}", "задать надпись"});
                     } else {
                         r.next.push_back({"params.list{" + ref + "}", "параметры виджета"});
                     }
                     r.next.push_back({"describe(\"" + type + "\")", "описание типа"});
                     return r;
                 });

    registry.add({"widget.move", "widgets", "Переместить виджет",
                  "Переместить виджет: позиция (x, y), другой контейнер (parent) или место в списке (перед before, после after).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"parent", ParamType::Integer, false, "новый контейнер (0 — корень слоя)", {}, "widgets.tree{layer=1}", ""},
                   {"before", ParamType::Integer, false, "вставить перед этим виджетом", {}, "widgets.tree{layer=1}", ""},
                   {"after", ParamType::Integer, false, "вставить после этого виджета", {}, "widgets.tree{layer=1}", ""},
                   {"x", ParamType::Integer, false, "новая PosX", {}, "", ""},
                   {"y", ParamType::Integer, false, "новая PosY", {}, "", ""}},
                  "widget.move{layer=1, widget=2, x=2500, y=3000}", true, {"widget.get", "widget.add"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     const bool place = has(args, "parent") || has(args, "before") || has(args, "after");
                     const bool position = has(args, "x") || has(args, "y");
                     if (!place && !position) {
                         return CommandResult::failure("BAD_PARAM", "нечего перемещать: укажите parent, before, after, x или y",
                                                       "пример: widget.move{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + ", x=2500}");
                     }
                     Widget* container = nullptr;
                     if (has(args, "parent")) {
                         const WidgetId parentId = static_cast<WidgetId>(intOr(args, "parent", 0));
                         container = parentId == 0 ? nullptr : layer->findWidget(parentId);
                         if (parentId != 0 && container == nullptr) {
                             return CommandResult::failure("NOT_FOUND", "контейнера " + std::to_string(parentId) + " нет в слое " + std::to_string(layer->id),
                                                           "дерево виджетов слоя: widgets.tree{layer=" + std::to_string(layer->id) + "}");
                         }
                         if (container != nullptr && !session.catalog().isContainer(container->type)) {
                             return CommandResult::failure("BAD_VALUE", "виджет " + std::to_string(parentId) + " (" + container->type + ") не контейнер",
                                                           "контейнеры: widgets.list{category=\"container\"}");
                         }
                         if (container != nullptr && isDescendant(*container, *widget)) {
                             return CommandResult::failure("BAD_VALUE", "виджет " + std::to_string(container->id) + " лежит внутри перемещаемого виджета",
                                                           "укажите контейнер вне поддерева виджета " + std::to_string(widget->id));
                         }
                     }
                     const auto sibling = [&](const char* key) -> Widget* {
                         if (!has(args, key)) return nullptr;
                         Widget* s = layer->findWidget(static_cast<WidgetId>(intOr(args, key, 0)));
                         return s != nullptr && s != widget ? s : nullptr;
                     };
                     Widget* before = sibling("before");
                     Widget* after = sibling("after");
                     for (const Widget* s : {static_cast<const Widget*>(before), static_cast<const Widget*>(after)}) {
                         if (s != nullptr && s->parent != container) {
                             return CommandResult::failure("BAD_VALUE", "виджет " + std::to_string(s->id) + " лежит не в том контейнере; передайте parent=" +
                                                                       std::to_string(s->parent != nullptr ? s->parent->id : 0),
                                                           "дерево виджетов слоя: widgets.tree{layer=" + std::to_string(layer->id) + "}");
                         }
                     }
                     std::string description = "перемещён виджет " + std::to_string(widget->id) + " (" + widget->name + ") в слой " + std::to_string(layer->id);
                     if (position) description += " в позицию " + std::to_string(intOr(args, "x", widget->posX())) + ", " + std::to_string(intOr(args, "y", widget->posY()));
                     if (has(args, "parent")) description += container != nullptr ? " в контейнер " + std::to_string(container->id) : " в корень слоя";
                     if (before != nullptr) description += " перед виджетом " + std::to_string(before->id);
                     if (after != nullptr) description += " после виджета " + std::to_string(after->id);
                     session.beginChange("widget.move", description, args, *doc, layer->id);
                     if (has(args, "x") && widget->find("PosX") != nullptr) widget->setFromText("PosX", std::to_string(intOr(args, "x", 0)), session.catalog());
                     if (has(args, "y") && widget->find("PosY") != nullptr) widget->setFromText("PosY", std::to_string(intOr(args, "y", 0)), session.catalog());
                     if (place) {
                         std::vector<Widget>* source = listHolding(layer->widgets, widget->id);
                         std::vector<Widget>& target = container != nullptr ? container->children : layer->widgets;
                         if (source != nullptr && source != &target) {
                             const auto it = std::find_if(source->begin(), source->end(), [widget](const Widget& w) { return w.id == widget->id; });
                             Widget moved = std::move(*it);
                             source->erase(it);
                             auto at = target.end();
                             const Widget* anchor = before != nullptr ? before : after;
                             if (anchor != nullptr) {
                                 at = std::find_if(target.begin(), target.end(), [anchor](const Widget& w) { return w.id == anchor->id; });
                                 if (after != nullptr && at != target.end()) ++at;
                             }
                             target.insert(at, std::move(moved));
                             widget = layer->findWidget(moved.id);
                         } else if (source == &target && (before != nullptr || after != nullptr)) {
                             const auto it = std::find_if(target.begin(), target.end(), [widget](const Widget& w) { return w.id == widget->id; });
                             Widget moved = std::move(*it);
                             target.erase(it);
                             auto at = target.end();
                             const Widget* anchor = before != nullptr ? before : after;
                             at = std::find_if(target.begin(), target.end(), [anchor](const Widget& w) { return w.id == anchor->id; });
                             if (after != nullptr && at != target.end()) ++at;
                             target.insert(at, std::move(moved));
                             widget = layer->findWidget(moved.id);
                         }
                     }
                     layer->fixParents();
                     if (session.commitChange() < 0 && !session.inScript()) {
                         return CommandResult::success(widgetSummary(*layer, *widget), "положение не изменилось");
                     }
                     session.notify(ChangeNotice::Kind::WidgetsChanged, doc, layer->id, widget->id);
                     return CommandResult::success(widgetSummary(*layer, *widget), description);
                 });

    registry.add({"widget.delete", "widgets", "Удалить виджет",
                  "Удалить виджет вместе с его детьми.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  "widget.delete{layer=1, widget=2}", true, {"widget.add", "undo"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     const WidgetId id = widget->id;
                     const std::string name = widget->name;
                     const std::string type = widget->type;
                     session.beginChange("widget.delete", "удалён виджет " + std::to_string(id) + " (" + name + ", " + type + ") из слоя " + std::to_string(layer->id),
                                         args, *doc, layer->id);
                     eraseWidget(layer->widgets, id);
                     layer->fixParents();
                     session.commitChange();
                     session.notify(ChangeNotice::Kind::WidgetsChanged, doc, layer->id, 0);
                     return CommandResult::success(object({{"deleted", id}, {"layer", layer->id}}), "удалён виджет " + std::to_string(id) + " (" + name + ", " + type + ")");
                 });

    registry.add({"widget.rename", "widgets", "Переименовать виджет",
                  "Новое имя виджета (name в DF).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"name", ParamType::String, true, "новое имя", {}, "", "\"button1\""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  "widget.rename{layer=1, widget=2, name=\"button1\"}", true, {"widget.get", "widget.move"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     const std::string name = stringOr(args, "name", "");
                     if (name.empty()) return CommandResult::failure("BAD_VALUE", "имя виджета не может быть пустым", "пример: name=\"button1\"");
                     const std::string previous = widget->name;
                     session.beginChange("widget.rename", "виджет " + std::to_string(widget->id) + " переименован: " + previous + " → " + name, args, *doc, layer->id);
                     widget->name = name;
                     session.commitChange();
                     session.notify(ChangeNotice::Kind::WidgetsChanged, doc, layer->id, widget->id);
                     return CommandResult::success(widgetSummary(*layer, *widget), "виджет " + std::to_string(widget->id) + " переименован: " + previous + " → " + name);
                 });
}

// ---------------------------------------------------------------------------
// params
// ---------------------------------------------------------------------------

void registerParamCommands(CommandRegistry& registry)
{
    CommandRegistry* reg = &registry;

    registry.add({"params.list", "params", "Параметры виджета",
                  "Все параметры виджета: имя, имя ARINC, тип, значение в DF, допустимые значения (перечислители), supplement, "
                  "доступность из UA (runtime).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  "params.list{layer=1, widget=1}", false, {"param.get", "param.set", "describe"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     JsonArray params;
                     for (const catalog::ParamDef* def : session.catalog().params(widget->type)) {
                         Value p = paramDefJson(*def, widget->type.c_str());
                         const Prop* prop = widget->find(def->name);
                         p["raw"] = prop != nullptr ? Value(prop->raw) : Value(nullptr);
                         p["value"] = prop != nullptr ? toJson(prop->value) : Value(nullptr);
                         p["set"] = prop != nullptr;
                         params.push_back(p);
                     }
                     CommandResult r = CommandResult::success(object({{"layer", layer->id}, {"widget", widget->id}, {"type", widget->type}, {"params", params}}),
                                                              "параметров у " + widget->type + ": " + std::to_string(params.size()));
                     r.next.push_back({"param.set{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + ", name=\"PosX\", value=2000}", "пример записи"});
                     return r;
                 });

    registry.add({"param.get", "params", "Прочитать параметр",
                  "Значение параметра виджета: текст из DF и разобранное значение.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"name", ParamType::String, true, "имя параметра", {}, "params.list{layer=1, widget=1}", ""}},
                  "param.get{layer=1, widget=1, name=\"Visible\"}", false, {"param.set", "params.list"}},
                 [reg](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     const std::string name = stringOr(args, "name", "");
                     const catalog::ParamDef* def = session.catalog().findParam(widget->type, name);
                     const Prop* prop = widget->find(name);
                     if (def == nullptr && prop == nullptr) {
                         Suggester suggester(*reg, session.catalog());
                         std::vector<std::string> suggests = suggester.paramsOf(widget->type, name);
                         std::string message = "у виджета " + widget->type + " нет параметра '" + name + "'";
                         if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                         CommandResult r = CommandResult::failure("NOT_FOUND", message, "параметры виджета: params.list{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + "}", suggests);
                         r.next.push_back({"describe(\"" + widget->type + "." + name + "\")", "описание параметра"});
                         return r;
                     }
                     Value out = object({{"layer", layer->id}, {"widget", widget->id}, {"type", widget->type}, {"name", name}});
                     if (prop != nullptr) {
                         out["raw"] = prop->raw;
                         out["value"] = toJson(prop->value);
                     } else {
                         out["raw"] = nullptr;
                         out["value"] = nullptr;
                     }
                     if (def != nullptr) out["param"] = paramDefJson(*def, nullptr);
                     return CommandResult::success(out, prop != nullptr ? name + " = " + prop->raw : "параметр " + name + " не задан");
                 });

    registry.add({"param.set", "params", "Записать параметр",
                  "Записать параметр виджета. Значение проверяется по каталогу: тип (целое, дробное, строка, A661_TRUE/A661_FALSE ...) "
                  "и перечислители. Числа записываются как текст DF, true/false — как A661_TRUE/A661_FALSE.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "текущий слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{layer=1}", ""},
                   {"name", ParamType::String, true, "имя параметра", {}, "params.list{layer=1, widget=1}", ""},
                   {"value", ParamType::Any, false, "новое значение", {}, "describe(\"A661_PUSH_BUTTON.Visible\")", ""}},
                  "param.set{layer=1, widget=2, name=\"LabelString\", value=\"Привет\"}", true, {"param.get", "params.list", "widget.get"}},
                 [reg](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     const std::string name = stringOr(args, "name", "");
                     const catalog::ParamDef* def = session.catalog().findParam(widget->type, name);
                     if (def == nullptr) {
                         Suggester suggester(*reg, session.catalog());
                         std::vector<std::string> suggests = suggester.paramsOf(widget->type, name);
                         std::string message = "у виджета " + widget->type + " нет параметра '" + name + "'";
                         if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                         CommandResult r = CommandResult::failure("NOT_FOUND", message, "параметры виджета: params.list{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + "}", suggests);
                         r.next.push_back({"describe(\"" + widget->type + "." + name + "\")", "описание параметра"});
                         if (!suggests.empty()) r.next.push_back({"param.set{layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id) + ", name=\"" + suggests.front() + "\", value=0}", "возможный параметр"});
                         return r;
                     }
                     if (!has(args, "value")) {
                         CommandResult r = CommandResult::failure("BAD_PARAM", "не указано value — новое значение параметра " + name,
                                                                 "тип и допустимые значения: describe(\"" + widget->type + "." + name + "\")");
                         r.next.push_back({"describe(\"" + widget->type + "." + name + "\")", "описание параметра"});
                         return r;
                     }
                     const std::string text = valueText(at(args, "value"));
                     if (auto bad = checkParamText(widget->type, *def, text); bad.has_value()) return *bad;
                     session.beginChange("param.set", "параметр " + name + " виджета " + std::to_string(widget->id) + " (" + widget->name + ") = " + text, args, *doc, layer->id);
                     std::string error;
                     if (!widget->setFromText(name, text, session.catalog(), &session.definition().graphics, &error)) {
                         session.rollbackChange();
                         return badValue(widget->type, *def, text);
                     }
                     if (session.commitChange() < 0 && !session.inScript()) {
                         return CommandResult::success(object({{"layer", layer->id}, {"widget", widget->id}, {"name", name}, {"raw", text}, {"unchanged", true}}),
                                                       "значение не изменилось");
                     }
                     session.notify(ChangeNotice::Kind::ParamsChanged, doc, layer->id, widget->id);
                     const Prop* after = widget->find(name);
                     Value out = object({{"layer", layer->id}, {"widget", widget->id}, {"name", name}, {"raw", after != nullptr ? after->raw : text}, {"value", after != nullptr ? toJson(after->value) : Value(nullptr)}});
                     CommandResult r = CommandResult::success(out, "параметр " + name + " виджета " + std::to_string(widget->id) + " = " + text);
                     const std::string ref = "layer=" + std::to_string(layer->id) + ", widget=" + std::to_string(widget->id);
                     r.next.push_back({"param.get{" + ref + ", name=\"" + name + "\"}", "прочитать значение"});
                     r.next.push_back({"screenshot{layer=" + std::to_string(layer->id) + "}", "снимок слоя"});
                     return r;
                 });
}

} // namespace arinc661::editor
