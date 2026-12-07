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
                  {key("types", kArray, "без layer: типы каталога [{name, category, category_title, container, supplement, params, default_name}]", true),
                   key("layer", kInteger, "с layer: идентификатор слоя", true),
                   key("widgets", kArray, "с layer: виджеты слоя [{layer, id, name, type, parent, x, y, width, height, ...}]", true)},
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
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "идентификатор слоя"), key("layer_name", kString, "имя слоя"), key("name", kString, "имя DF"),
                   key("widgets", kArray, "виджеты корня слоя, дети внутри: [{layer, id, name, type, parent, x, y, width, height, children: [...]}]")},
                  "widgets.tree{}", false, {"widget.get", "widget.add"}},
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
                     if (!tree.empty()) r.next.push_back({"widget.get{widget=" + std::to_string(layer->widgets.front().id) + "}", "первый виджет слоя"});
                     return r;
                 });

    registry.add({"widget.get", "widgets", "Виджет",
                  "Виджет со всеми параметрами (имя, текст из DF, разобранное значение, тип по каталогу).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  widgetKeys(true), "widget.get{widget=1}", false, {"params.list", "param.set", "widget.add"}},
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
                     for (const Prop& p : widget->props) params.push_back(paramJson(*widget, p, session.catalog(), &session.definition().graphics));
                     out["params"] = params;
                     CommandResult r = CommandResult::success(out, "виджет " + std::to_string(widget->id) + " (" + widget->type + ")");
                     r.next.push_back({"param.set{widget=" + std::to_string(widget->id) + ", name=\"PosX\", value=2000}", "изменить параметр"});
                     r.next.push_back({"describe(\"" + widget->type + "\")", "описание типа"});
                     return r;
                 });

    registry.add({"widget.aabb", "widgets", "Границы виджета",
                  "Прямоугольник (AABB) виджета вместе с потомками в координатах слоя, 1/100 мм: x, y — левый верхний угол, "
                  "width, height — размеры. Графический примитив занимает место между своими точками. Виджет с рамкой занимает "
                  "рамку и размер, которые берёт отрисовщик. Виджет без рамки и без детей (коннектор, масштабирование данных) "
                  "не занимает места: empty=true. Текст шире рамки и легенда числового поля в границы не входят.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "слой"), key("id", kInteger, "идентификатор"), key("name", kString, "имя"),
                   key("type", kString, "тип ARINC 661"), key("parent", kInteger, "id контейнера (нет ключа: корень слоя)", true),
                   key("x", kInteger, "левый край, 1/100 мм"), key("y", kInteger, "верхний край, 1/100 мм"),
                   key("width", kInteger, "ширина"), key("height", kInteger, "высота"),
                   key("x2", kInteger, "правый край"), key("y2", kInteger, "нижний край"),
                   key("own", kObject, "рамка самого виджета без детей: {x, y, width, height, x2, y2, empty}"),
                   key("empty", kBoolean, "виджет не занимает места"), key("inside_layer", kBoolean, "границы лежат внутри слоя"),
                   key("children", kInteger, "число потомков (дети, внуки ...)")},
                  "widget.aabb{widget=1}", false, {"widgets.at_point", "widget.move"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     Widget* widget = widgetOf(*layer, args, &failure);
                     if (widget == nullptr) return failure;
                     return aabbResult(session.catalog(), *layer, *widget);
                 });

    registry.add({"widgets.at_point", "widgets", "Виджеты в точке",
                  "Щуп слоя: виджеты, чьи границы (widget.aabb, с потомками) накрывают точку x, y слоя, — от самого глубокого до корня. "
                  "Пустой список означает, что точка свободна; тогда nearest называет ближайший виджет и расстояние до его границ.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"x", ParamType::Integer, true, "X точки, 1/100 мм", {}, "", "1000"},
                   {"y", ParamType::Integer, true, "Y точки, 1/100 мм", {}, "", "1000"},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "идентификатор слоя"), key("x", kInteger, "X точки"), key("y", kInteger, "Y точки"),
                   key("widgets", kArray, "виджеты в точке, от глубокого к корню: [{id, name, type, parent, depth, x, y, width, height, x2, y2}]"),
                   key("nearest", kObject, "у свободной точки: {id, name, type, distance} — ближайший виджет и расстояние до его границ", true)},
                  "widgets.at_point{x=1000, y=1000}", false, {"widget.aabb", "widget.get"}},
                 [](EditorSession& session, const Value& args) {
                     CommandResult failure;
                     Document* doc = documentOf(session, args, &failure);
                     if (doc == nullptr) return failure;
                     Layer* layer = layerOf(session, *doc, args, &failure);
                     if (layer == nullptr) return failure;
                     const std::int64_t px = intOr(args, "x", 0);
                     const std::int64_t py = intOr(args, "y", 0);
                     struct Hit {
                         const Widget* widget;
                         Bounds box;
                         std::int64_t depth;
                     };
                     std::vector<Hit> hits;
                     const Widget* nearest = nullptr;
                     double best = 0.0;
                     layer->walkWidgets([&](const Widget& w) {
                         const Bounds box = widgetBounds(session.catalog(), w);
                         if (box.empty) return true;
                         if (box.contains(px, py)) hits.push_back({&w, box, depthOf(w)});
                         const double distance = box.distance(px, py);
                         if (nearest == nullptr || distance < best) {
                             nearest = &w;
                             best = distance;
                         }
                         return true;
                     });
                     std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.depth > b.depth; });
                     const std::string point = "(" + std::to_string(px) + ", " + std::to_string(py) + ")";
                     JsonArray out;
                     std::string names;
                     for (std::size_t i = 0; i < hits.size(); ++i) {
                         const Hit& hit = hits[i];
                         out.push_back(object({{"id", hit.widget->id},
                                               {"name", hit.widget->name},
                                               {"type", hit.widget->type},
                                               {"parent", hit.widget->parent != nullptr ? json(hit.widget->parent->id) : json(nullptr)},
                                               {"depth", hit.depth},
                                               {"x", hit.box.x},
                                               {"y", hit.box.y},
                                               {"width", hit.box.w},
                                               {"height", hit.box.h},
                                               {"x2", hit.box.right()},
                                               {"y2", hit.box.bottom()}}));
                         if (i < 6) names += (i > 0 ? ", " : "") + hit.widget->name;
                     }
                     if (hits.size() > 6) names += " …";
                     const std::int64_t rounded = static_cast<std::int64_t>(std::round(best));
                     CommandResult r = CommandResult::success(object({{"layer", layer->id}, {"x", px}, {"y", py}, {"widgets", out}}),
                                                               hits.empty() ? "точка " + point + " свободна"
                                                                            : "в точке " + point + " виджетов: " + std::to_string(hits.size()) + " — " + names);
                     if (hits.empty() && nearest != nullptr) {
                         // CommandResult::success copies its value: the key goes to the copy
                         r.value["nearest"] = object({{"id", nearest->id}, {"name", nearest->name}, {"type", nearest->type}, {"distance", rounded}});
                         r.message += "; ближайший виджет " + std::to_string(nearest->id) + " (" + nearest->name + "): " + std::to_string(rounded);
                         r.next.push_back({"widget.aabb{widget=" + std::to_string(nearest->id) + "}", "границы ближайшего виджета"});
                     } else if (!hits.empty()) {
                         r.next.push_back({"widget.aabb{widget=" + std::to_string(hits.front().widget->id) + "}", "границы самого глубокого виджета"});
                         r.next.push_back({"widget.get{widget=" + std::to_string(hits.front().widget->id) + "}", "параметры виджета"});
                     }
                     if (px < 0 || py < 0 || px > layer->width || py > layer->height) {
                         r.warn("x", "точка " + point + " лежит вне слоя " + std::to_string(layer->width) + " × " + std::to_string(layer->height),
                                "0 … " + std::to_string(layer->width - 1));
                     }
                     return r;
                 });

    registry.add({"widget.add", "widgets", "Добавить виджет",
                  "Виджет типа type в показанный слой (или в контейнер parent) перед/после виджета before/after либо в конец списка. "
                  "Идентификатор — первый свободный (или id), имя — от типа (pushButton, pushButton_1 ...) или name. Позиция x, y "
                  "по умолчанию 500,500 (или под соседом); у типа без PosX (линия, дуга) аргументы x, y не применяются — ответ "
                  "предупреждает об этом. params — начальные значения параметров; значения проверяются по каталогу, цвет, шрифт и "
                  "стиль линии принимают имя из таблицы графики или индекс.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"type", ParamType::String, true, "тип виджета (имя ARINC 661)", {}, "widgets.list()", ""},
                   {"parent", ParamType::Integer, false, "контейнер (id виджета); по умолчанию — корень слоя", {}, "widgets.tree{}", ""},
                   {"before", ParamType::Integer, false, "вставить перед этим виджетом", {}, "widgets.tree{}", ""},
                   {"after", ParamType::Integer, false, "вставить после этого виджета", {}, "widgets.tree{}", ""},
                   {"x", ParamType::Integer, false, "PosX, 1/100 мм", {}, "", "500"},
                   {"y", ParamType::Integer, false, "PosY, 1/100 мм", {}, "", "500"},
                   {"name", ParamType::String, false, "имя виджета", {}, "", "\"button1\""},
                   {"id", ParamType::Integer, false, "идентификатор (по умолчанию первый свободный)", {}, "", ""},
                   {"params", ParamType::Object, false, "начальные значения параметров", {}, "describe(\"A661_PUSH_BUTTON\")", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  widgetKeys(true), "widget.add{type=\"A661_PUSH_BUTTON\"}", true, {"param.set", "widget.move", "widget.delete", "describe"}},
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
                     // every new widget gets a PosX/PosY text (the editor keeps the essentials); only the catalogue decides
                     const bool typeHasX = session.catalog().findParam(type, "PosX") != nullptr;
                     const bool typeHasY = session.catalog().findParam(type, "PosY") != nullptr;
                     if (typeHasX) widget.setFromText("PosX", std::to_string(x), session.catalog());
                     if (typeHasY) widget.setFromText("PosY", std::to_string(y), session.catalog());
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
                     // x, y given for a type without PosX/PosY: they did not apply
                     warnPosition(r, session.catalog(), type, has(args, "x") && !typeHasX, has(args, "y") && !typeHasY);
                     const std::string ref = "widget=" + std::to_string(id);
                     if (session.catalog().findParam(type, "LabelString") != nullptr) {
                         r.next.push_back({"param.set{" + ref + ", name=\"LabelString\", value=\"Привет\"}", "задать надпись"});
                     } else {
                         r.next.push_back({"params.list{" + ref + "}", "параметры виджета"});
                     }
                     r.next.push_back({"describe(\"" + type + "\")", "описание типа"});
                     return r;
                 });

    registry.add({"widget.move", "widgets", "Переместить виджет",
                  "Переместить виджет: позиция (x, y), другой контейнер (parent) или место в списке (перед before, после after). "
                  "У типа без PosX/PosY аргументы x, y не применяются — ответ предупреждает об этом.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"parent", ParamType::Integer, false, "новый контейнер (0 — корень слоя)", {}, "widgets.tree{}", ""},
                   {"before", ParamType::Integer, false, "вставить перед этим виджетом", {}, "widgets.tree{}", ""},
                   {"after", ParamType::Integer, false, "вставить после этого виджета", {}, "widgets.tree{}", ""},
                   {"x", ParamType::Integer, false, "новая PosX", {}, "", ""},
                   {"y", ParamType::Integer, false, "новая PosY", {}, "", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  widgetKeys(false), "local b = widget.add{type=\"A661_PUSH_BUTTON\"}\nwidget.move{widget=b.data.id, x=2500, y=3000}", true, {"widget.get", "widget.add"}},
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
                                                       "пример: widget.move{widget=" + std::to_string(widget->id) + ", x=2500}");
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
                     const bool hasX = session.catalog().findParam(widget->type, "PosX") != nullptr;
                     const bool hasY = session.catalog().findParam(widget->type, "PosY") != nullptr;
                     std::string description = "перемещён виджет " + std::to_string(widget->id) + " (" + widget->name + ") в слой " + std::to_string(layer->id);
                     if (position && hasX && hasY) description += " в позицию " + std::to_string(intOr(args, "x", widget->posX())) + ", " + std::to_string(intOr(args, "y", widget->posY()));
                     if (has(args, "parent")) description += container != nullptr ? " в контейнер " + std::to_string(container->id) : " в корень слоя";
                     if (before != nullptr) description += " перед виджетом " + std::to_string(before->id);
                     if (after != nullptr) description += " после виджета " + std::to_string(after->id);
                     session.beginChange("widget.move", description, args, *doc, layer->id);
                     if (has(args, "x") && hasX) widget->setFromText("PosX", std::to_string(intOr(args, "x", 0)), session.catalog());
                     if (has(args, "y") && hasY) widget->setFromText("PosY", std::to_string(intOr(args, "y", 0)), session.catalog());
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
                         CommandResult r = CommandResult::success(widgetSummary(*layer, *widget), "положение не изменилось");
                         warnPosition(r, session.catalog(), widget->type, has(args, "x") && !hasX, has(args, "y") && !hasY);
                         return r;
                     }
                     session.notify(ChangeNotice::Kind::WidgetsChanged, doc, layer->id, widget->id);
                     CommandResult r = CommandResult::success(widgetSummary(*layer, *widget), description);
                     warnPosition(r, session.catalog(), widget->type, has(args, "x") && !hasX, has(args, "y") && !hasY);
                     return r;
                 });

    registry.add({"widget.delete", "widgets", "Удалить виджет",
                  "Удалить виджет вместе с его детьми.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("deleted", kInteger, "идентификатор удалённого виджета"), key("layer", kInteger, "слой")},
                  "local b = widget.add{type=\"A661_PUSH_BUTTON\"}\nwidget.delete{widget=b.data.id}", true, {"widget.add", "undo"}},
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
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"name", ParamType::String, true, "новое имя", {}, "", "\"button1\""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  widgetKeys(false), "local b = widget.add{type=\"A661_PUSH_BUTTON\"}\nwidget.rename{widget=b.data.id, name=\"button1\"}", true, {"widget.get", "widget.move"}},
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
                  "доступность из UA (runtime). Цвет, шрифт и стиль линии возвращают оба значения: индекс (value) и имя из таблицы графики (name).",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "слой"), key("widget", kInteger, "идентификатор виджета"), key("type", kString, "тип виджета"),
                   key("params", kArray, "параметры: [{name, arinc_id, type, wire_type, api, runtime, event, supplement, allowed?, table?, example, raw, value, set, name?, rgb?}]")},
                  "params.list{widget=1}", false, {"param.get", "param.set", "describe"}},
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
                         if (prop != nullptr && isGraphicsIndex(*def)) {
                             if (auto index = resolvedIndex(*prop, *def, session.definition().graphics)) {
                                 Value resolved = object({{"index", *index}});
                                 addTableForms(resolved, *def, *index, session.definition().graphics);
                                 p["resolved"] = resolved;
                             }
                         }
                         params.push_back(p);
                     }
                     CommandResult r = CommandResult::success(object({{"layer", layer->id}, {"widget", widget->id}, {"type", widget->type}, {"params", params}}),
                                                              "параметров у " + widget->type + ": " + std::to_string(params.size()));
                     r.next.push_back({"param.set{widget=" + std::to_string(widget->id) + ", name=\"PosX\", value=2000}", "пример записи"});
                     return r;
                 });

    registry.add({"param.get", "params", "Прочитать параметр",
                  "Значение параметра виджета: текст из DF и разобранное значение; для цвета, шрифта и стиля линии — имя из таблицы графики и RGB.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"name", ParamType::String, true, "имя параметра", {}, "params.list{widget=1}", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "слой"), key("widget", kInteger, "идентификатор виджета"), key("type", kString, "тип виджета"),
                   key("name", kString, "имя параметра"), key("raw", kString, "текст из DF (null: параметр не задан)", true), key("value", kInteger, "разобранное значение: число, строка, массив или null", true),
                   key("param", kObject, "описание параметра из каталога", true), key("resolved", kObject, "для цвета/шрифта: {index, name, rgb?}", true)},
                  "param.get{widget=1, name=\"Visible\"}", false, {"param.set", "params.list"}},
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
                         CommandResult r = paramMissing(session.catalog(), widget->type, name, suggester.paramsOf(widget->type, name),
                                                    "параметры виджета: params.list{widget=" + std::to_string(widget->id) + "}");
                         r.next.push_back({"params.list{widget=" + std::to_string(widget->id) + "}", "параметры виджета"});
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
                     if (def != nullptr) {
                         out["param"] = paramDefJson(*def, nullptr);
                         if (prop != nullptr && isGraphicsIndex(*def)) {
                             if (auto index = resolvedIndex(*prop, *def, session.definition().graphics)) {
                                 Value resolved = object({{"index", *index}});
                                 addTableForms(resolved, *def, *index, session.definition().graphics);
                                 out["resolved"] = resolved;
                             }
                         }
                     }
                     std::string message = prop != nullptr ? name + " = " + prop->raw : "параметр " + name + " не задан";
                     if (def != nullptr && prop != nullptr && isGraphicsIndex(*def)) {
                         if (auto index = resolvedIndex(*prop, *def, session.definition().graphics)) {
                             Value resolved = object({{"index", *index}});
                             addTableForms(resolved, *def, *index, session.definition().graphics);
                             if (at(resolved, "name").is_string()) message += " (" + at(resolved, "name").get<std::string>() + ", индекс " + std::to_string(*index) + ")";
                         }
                     }
                     return CommandResult::success(out, message);
                 });

    registry.add({"param.set", "params", "Записать параметр",
                  "Записать параметр виджета. Значение проверяется по каталогу: тип (целое, дробное, строка, A661_TRUE/A661_FALSE ...) "
                  "и перечислители. Цвет, шрифт и стиль линии принимают имя из таблицы графики (describe(\"colors\")) или индекс; "
                  "ответ называет оба значения. Числа записываются как текст DF, true/false — как A661_TRUE/A661_FALSE.",
                  {{"layer", ParamType::Integer, false, "слой", {}, "layers.list()", "показанный слой"},
                   {"widget", ParamType::Any, true, "идентификатор или имя виджета", {}, "widgets.tree{}", ""},
                   {"name", ParamType::String, true, "имя параметра", {}, "params.list{widget=1}", ""},
                   {"value", ParamType::Any, false, "новое значение", {}, "describe(\"A661_PUSH_BUTTON.Visible\")", ""},
                   {"document", ParamType::String, false, "имя DF (по умолчанию текущий)", {}, "df.list()", ""}},
                  {key("layer", kInteger, "слой"), key("widget", kInteger, "идентификатор виджета"), key("name", kString, "имя параметра"),
                   key("raw", kString, "текст, записанный в DF"), key("value", kInteger, "разобранное значение: число, строка, массив"),
                   key("unchanged", kBoolean, "значение уже стояло", true), key("resolved", kObject, "для цвета/шрифта: {index, name, rgb?}", true)},
                  "local b = widget.add{type=\"A661_PUSH_BUTTON\"}\nparam.set{widget=b.data.id, name=\"LabelString\", value=\"Привет\"}", true, {"param.get", "params.list", "widget.get"}},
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
                         CommandResult r = paramMissing(session.catalog(), widget->type, name, suggests,
                                                    "параметры виджета: params.list{widget=" + std::to_string(widget->id) + "}");
                         r.next.push_back({"params.list{widget=" + std::to_string(widget->id) + "}", "параметры виджета"});
                         if (!suggests.empty()) r.next.push_back({"param.set{widget=" + std::to_string(widget->id) + ", name=\"" + suggests.front() + "\", value=0}", "возможный параметр"});
                         return r;
                     }
                     if (!has(args, "value")) {
                         CommandResult r = CommandResult::failure("BAD_PARAM", "не указано value — новое значение параметра " + name,
                                                                  "тип и допустимые значения: describe(\"" + widget->type + "." + name + "\")");
                         r.next.push_back({"describe(\"" + widget->type + "." + name + "\")", "описание параметра"});
                         return r;
                     }
                     const std::string text = valueText(at(args, "value"));
                     if (auto bad = checkParamText(widget->type, *def, text, &session.definition().graphics); bad.has_value()) return *bad;
                     session.beginChange("param.set", "параметр " + name + " виджета " + std::to_string(widget->id) + " (" + widget->name + ") = " + text, args, *doc, layer->id);
                     std::string error;
                     if (!widget->setFromText(name, text, session.catalog(), &session.definition().graphics, &error)) {
                         session.rollbackChange();
                         return badValue(widget->type, *def, text, &session.definition().graphics);
                     }
                     if (session.commitChange() < 0 && !session.inScript()) {
                         CommandResult r = CommandResult::success(object({{"layer", layer->id}, {"widget", widget->id}, {"name", name}, {"raw", text}, {"unchanged", true}}),
                                                                   "значение не изменилось");
                         if (isGraphicsIndex(*def)) {
                             if (const Prop* after = widget->find(name); after != nullptr) {
                                 if (auto index = resolvedIndex(*after, *def, session.definition().graphics)) {
                                     Value resolved = object({{"index", *index}});
                                     addTableForms(resolved, *def, *index, session.definition().graphics);
                                     r.value["resolved"] = resolved;
                                 }
                             }
                         }
                         return r;
                     }
                     session.notify(ChangeNotice::Kind::ParamsChanged, doc, layer->id, widget->id);
                     const Prop* after = widget->find(name);
                     Value out = object({{"layer", layer->id}, {"widget", widget->id}, {"name", name}, {"raw", after != nullptr ? after->raw : text}, {"value", after != nullptr ? toJson(after->value) : Value(nullptr)}});
                     std::string message = "параметр " + name + " виджета " + std::to_string(widget->id) + " = " + text;
                     if (isGraphicsIndex(*def) && after != nullptr) {
                         if (auto index = resolvedIndex(*after, *def, session.definition().graphics)) {
                             Value resolved = object({{"index", *index}});
                             addTableForms(resolved, *def, *index, session.definition().graphics);
                             out["resolved"] = resolved;
                             message += " (" + std::string(displayType(*def)) + " " + std::to_string(*index) + (at(resolved, "name").is_string() ? ", " + at(resolved, "name").get<std::string>() : "") + ")";
                         }
                     }
                     CommandResult r = CommandResult::success(out, message);
                     const std::string ref = "widget=" + std::to_string(widget->id);
                     r.next.push_back({"param.get{" + ref + ", name=\"" + name + "\"}", "прочитать значение"});
                     r.next.push_back({"screenshot{}", "снимок слоя"});
                     return r;
                 });
}

} // namespace arinc661::editor
