# AGENTS.md — что нужно знать агенту о проекте cxx661

Этот файл читает агент при старте сессии (opencode и другие AGENTS.md-агенты).
Подробности — в `app/README.md`. Здесь только то, что нужно до первой команды.

## Что это

Чистая комната (clean room): порт Java-инструментария ARINC 661 `j661fx` (j661 1.8.3b4)
на C++23 / C17. Оригинал лежит в `~/toolchains/j661fx`. Его код не читают, не запускают
и не копируют. Источник терминов — стандарт ARINC 661 (Part 1, Supplement 8).

Три программы: **сервер** (симулятор CDS), **клиент** (тестовое приложение UA),
**редактор** Definition Files (DF). Общая логика — в библиотеках, интерфейс отдельно.

## Карта репозитория

```
AGENTS.md                  этот файл
craft.json                 состояние проекта Craft Anything (его файл, не править руками)
investigation.cany/        память исследования: brief, plan, hypotheses, findings, handoff, journal
reference/                 картинки для строителя (как выглядит редактор)
harness/                   установка харнесса проверки русского текста + словарь терминов проекта
app/                       сам проект (CMake-монорепозиторий)
  README.md                документация проекта: сборка, запуск, API команд, Lua, сервер, MCP
  build/cmake/             логика сборки, cpm, Find-модули, рецепты Lua и sol2
  projects/lib/arinc661-*  библиотеки (core, net, gl, render, editor-core, script, rpc, ui-wx)
  projects/bin/cxx661-*      тонкие main.cpp трёх программ
  tools/mcp-shim/          Python-шим: MCP stdio → порт редактора
  tools/check_examples.py  проверка примеров README и hello через живой редактор
  tools/gen_widget_catalog.py  генератор каталога виджетов из arincWidgets.xml
  config/                  .properties, DefGraphics.xml, DefPictures.xml, LookAndFeel.xml
  sampleFiles/             образцы DF; основной — ARINC_WidgetSet1.xml (слой 56, 10000×10000)
  docs/                    стандарт ARINC 661 в PDF — НЕ в git (авторские права)
  Cargo.toml, build.rs     мостик для Craft Anything: cargo build вызывает CMake
```

Корневой `CMakeLists.txt` делает `project(cxx661)` и включает `build/cmake/main.cmake`.
Каждый подпроект в `projects/lib|bin` — самостоятельный CMake-проект: зависимости через
обычный `find_package`, свои библиотеки ищут локальные Find-модули.

## Другой компьютер: что нужно

| Что | Где на машине автора | Если нет |
|---|---|---|
| gcc 15.1 | `~/toolchains/gcc-15.1.0-x86_64` | пресет `default` берёт системный компилятор (нужен C++23) или задайте `CXX661_GCC_ROOT` |
| `cpm` + кладовая | `~/workspace/personal/cpm`, кэш `~/cmake/cpm_cache`, `cpm env` | поставить cpm; при пустом кэше зависимости качаются из сети |
| wxWidgets 3.3.4 | кладовая cpm | нужен GTK 3 dev-пакет (`libgtk+3-devel` / `libgtk-3-dev`) |
| Ninja, CMake ≥ 3.28, Python 3 + Jinja2 | системные | `pip install jinja2` |
| Rust (только для мостика Craft Anything) | `~/.cargo/bin` | не обязателен для сборки через CMake |
| харнесс русских проверок | `~/workspace/personal/dev-harness` (github: valdemar-const/dev-harness) | `sh harness/install.sh` |
| opencode MCP `cxx661-editor` | `opencode.json` в корне (не в git) | `opencode mcp add cxx661-editor -- python3 <путь>/app/tools/mcp-shim/mcp_shim.py --port 8661` |

`.local-sdk/gtk3/` — локальный SDK без root, на другой машине не нужен.

## Сборка, тесты, запуск

Все команды — из `app/`.

```sh
cmake --preset gcc-15 && cmake --build --preset gcc-15      # или cmake --preset default
ctest --test-dir out/default --output-on-failure            # 5 наборов: core, net, editor-core, script, rpc
out/default/bin/cxx661-editor sampleFiles/ARINC_WidgetSet1.xml
out/default/bin/cxx661-server                                 # config/arincWindowClient1.properties
cargo build && target/...                                   # мостик Craft Anything (запускает cxx661-server)
```

После сборки CMake копирует `config/`, `sampleFiles/` и `tools/` в `out/<preset>/bin/assets/`.
Программы берут ресурсы оттуда; относительные пути команд тоже идут от `assets/`.
Если изменились только данные, обновите копию: `cmake --build --preset default --target cxx661-assets`.

Самопроверки без экрана (пишут в Output и stdout):

```sh
CXX661_SMOKE=rpc      out/default/bin/cxx661-editor --screenshot shots/rpc.png
CXX661_SMOKE=feedback out/default/bin/cxx661-editor --screenshot shots/feedback.png
CXX661_SMOKE=layout   out/default/bin/cxx661-editor --screenshot shots/layout.png
python3 tools/check_examples.py --port 8661                # редактор должен быть запущен
```

Каждая программа принимает `--screenshot file.png`: рисует ~120 кадров, сохраняет PNG и
выходит. Craft Anything снимает так окно после сборки; без этой опции сборка не проходит.

## Управление редактором (API для агентов)

Редактор открывает `http://127.0.0.1:8661` (занято → 8662…8665). JSON-RPC 2.0 over HTTP.
Методы: `hello`, `help`, `describe`, `eval_script`, `screenshot`, любая команда реестра по имени.
Через MCP-шим те же инструменты: `eval_script`, `help`, `describe`, `screenshot`.

```lua
-- команда — Lua-функция с точкой в имени и таблица именованных аргументов
local b = widget.add{type="A661_PUSH_BUTTON"}          -- layer не нужен: берётся показанный
param.set{widget=b.data.id, name="LabelString", value="Привет"}
local r = layers.list(); return r.data.layers          -- данные всегда под ключом data
history.list(); undo(); redo(); history["goto"]{index=0}
```

Факты, которые экономят время:

- Один запуск скрипта — одна запись истории. Ошибочный запуск откатывается целиком
  (`rolled_back: true`); `keep_changes=true` оставляет правки и называет запись истории.
- Ошибка несёт `code`, `message`, `hint`, `suggest` («возможно, вы имели в виду») и `next`.
  Неверный аргумент — не ошибка, а `warnings` в ответе. Читайте их.
- Имена: команда виджета — `widget.get`, группа — `widgets.list` / `widgets.tree`
  (`widgets.list` перечисляет типы, не экземпляры). `widgets.get` нет.
- `A661_GP_LINE` не имеет `PosX/PosY`: начало и конец — `PosXStart/PosYStart/PosXEnd/PosYEnd`.
- Цвета принимают индекс и имя: `value="lightGray"`. Таблица: `describe("colors")`,
  `graphics.colors{}`; шрифты и стили линий — так же. Цвет хранится в `config/DefGraphics.xml`.
- `screenshot{rect={x,y,w,h}, scale}` даёт ровно `w·scale × h·scale` пикселей.
- Ошибка Lua (nil-поле, не тот ключ) отвечает теми же полями, что и ошибка команды.
- `describe("команда")` показывает ключи `data` и их типы. Начинайте с `describe()`.

## Правила проекта

- **Чистая комната.** Ничего из `~/toolchains/j661fx` не читать и не запускать.
  Доверенный источник — `app/docs/*.pdf` (в git их нет) и каталог виджетов.
- **Коммит этапа — один.** Правки по замечаниям входят в него через amend.
- **PDF стандарта не коммитить** (исключены в `.git/info/exclude`).
- **Не коммитить** transient-файлы Craft Anything: `build-activity.log`, `feed.json`,
  `usage.json`, `inbox/`, `checks/`, `capture/`, `pinned/`, `*.lock` (уже в `.gitignore`).
- Командный слой (`arinc661-editor-core`) не знает wxWidgets и Lua. Скрипты не трогают GUI:
  команды уходят в основной поток через очередь.
- Лицензия Apache-2.0: зависимости только с совместимыми лицензиями.
- Каждый исполняемый файл сохраняет `--screenshot`. Мостик Cargo должен собираться.

## Русский текст и хуки

Хуки `pre-commit` и `commit-msg` проверяют русский текст новых строк: орфографию, жаргон,
грамматику и стиль УТР (ГОСТ Р 58049-2017). Предупреждение блокирует коммит так же, как
ошибка. `--no-verify` — только по явному разрешению человека.

Как писать, чтобы пройти с первого раза:

- Предложение — не больше 20 слов, абзац — не больше 6 предложений.
- Действительный залог, настоящее время, без причастий и деепричастий
  («редактор откатывает», а не «откатывается»; «который читает», а не «читающий»).
- Без жаргона: «привязка» вместо «биндинг», «архив tar» вместо «тарболл», «холст» вместо «канвы».
  Жаргон блокируют даже в кавычках и в цитатах запросов — перескажите своими словами.
- Термины проекта — в `harness/spell_ru_allowlist.txt` (виджет, таймаут, шим, полилиния…).
  Новое слово проекта добавляйте туда, а не подбирайте «косячное» слово ради пропуска.
- Инструмент грамматики вырезает код: знак препинания сразу после inline-кода перед `)`
  даёт ложное срабатывание. Переставьте слова, не отключайте правило.

Установка харнесса на новой машине (файлы харнесса скрыты от индекса через `.git/info/exclude`):

```sh
sh harness/install.sh                       # HARNESS=<путь к dev-harness>, по умолчанию ~/workspace/personal/dev-harness
just hooks enable                           # core.hooksPath = .githooks
just lint app/README.md                     # орфография: just spell, грамматика: just grammar
```

## Состояние проекта (декабрь 2026)

Сделано: ядро ARINC 661 (модель, каталог Supplements 2–8, DF XML, протокол Part 1 4.5.4),
рендерер OpenGL 3.3 Core, три программы, wxAUI-раскладка с восстановлением, слой команд
с историей, Lua 5.4 с песочницей, локальный сервер управления, MCP-шим, настройки TOML,
подсказки и предупреждения для агентов, самопроверки без экрана.

Не сделано: Look and Feel стили оригинала (список читается, вид не меняется), Java-плагины
(Scenario, Scripting, Debug Tools), маски-клиппинги произвольной формы, элементы карт
(`A661_MAP*` — просто контейнеры), анимации Supplement 6, binary DF (читается и пишется XML),
файл LICENSE для Apache-2.0.

## Ловушки

- `registry.execute` принимает имя команды, а не вызов Lua.
- `CommandResult::success` копирует значение: ставьте `r.value` после неё, а не локальный `out`.
- `df.new` не закрывает предыдущий DF: вкладки копятся (так задумано, ради несохранённых правок).
- `wxString::Format` падает на не-ASCII в строке формата (`api_panels.cpp`, консоль) — не
  вставляйте юникод в format-строку.
- wxAUI `LoadPerspective` прячет панели без имени: у каждой панели постоянное имя.
- Автоматизация мыши через XTest ненадёжна (окно может быть вне экрана). Для трасс падений —
  gdb batch с `--args out/default/bin/cxx661-editor`.
- Не `pkill -f` по шаблону, который есть в вашей же командной строке; используйте `pkill -x cxx661-editor`.
- Просмотрщик PNG агента показывает рамку «TEXT», которой нет в файле — обрежьте и проверьте.
- `investigation.cany/` ведёт Craft Anything: `core_handoff_write` в конце хода,
  `core_brief_write` и `core_plan_update` до анализа. Handoff предыдущего хода — в `handoff.md`.
