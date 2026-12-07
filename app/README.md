# cxx661 — инструментарий ARINC 661 на C++23

Это порт Java-инструментария ARINC 661 (`~/toolchains/j661fx`, j661 1.8.3b4) на современный
C/C++ стек. В нём три программы. **Сервер** — симулятор CDS, системы отображения кабины.
**Клиент** — тестовое приложение UA. Оно шлёт команды виджетам. **Редактор** правит файлы
определений (DF). Все программы используют общую библиотеку бизнес-логики. Библиотека не
зависит от интерфейса.

| Слой | Что это | Технологии |
|---|---|---|
| `projects/lib/arinc661-core` | модель (слои, виджеты, символы, картинки, таблицы цветов и шрифтов), каталог виджетов ARINC 661 (Supplements 2–8), чтение/запись DF XML, двоичный протокол UA ↔ CDS (Part 1, 4.5.4), среда выполнения CDS, конфигурация `.properties` | pugixml, tomlplusplus, spdlog |
| `projects/lib/arinc661-net` | TCP-сервер, UDP, TCP/UDP-клиенты, кадрирование сообщений | Boost.Asio |
| `projects/lib/arinc661-gl` | **реентерабельный glad** (режим `MX`: указатели функций — поля структуры `GladGLContext`, не глобальные переменные), OpenGL 3.3 Core | glad 2.0.8 из кладовой cpm |
| `projects/lib/arinc661-render` | отрисовка слоёв/виджетов в OpenGL 3.3 Core | glm, spdlog |
| `projects/lib/arinc661-editor-core` | **слой команд** редактора: реестр команд над открытым DF (имя, параметры с типами, описание, пример, ключи `data`), история изменений (undo/redo/goto, скрипт — одна запись, отмена ошибочного запуска), таблицы графики (цвета, шрифты, стили линий), предупреждения, подсказки «возможно, вы имели в виду», настройки приложения (TOML) | nlohmann_json, rapidfuzz |
| `projects/lib/arinc661-script` | **Lua внутри редактора**: каждая команда — Lua-функция с тем же именем; песочница без os/io/require/load/debug/package, лимиты инструкций (точный счётчик), времени и памяти; команды уходят в основной поток через очередь, таймаут отвечает ошибкой с подсказкой | Lua 5.4.9 (официальный архив tar, свой рецепт), sol2 3.5.0 |
| `projects/lib/arinc661-rpc` | **локальный сервер управления**: JSON-RPC 2.0 over HTTP на 127.0.0.1 (hello, help, describe, eval_script с keep_changes, screenshot с rect/scale и любая команда по имени) | Boost.Asio, nlohmann_json |
| `projects/lib/arinc661-ui-wx` | окна, панели, область рисования `wxGLCanvas`, растеризация текста и картинок через wxWidgets; панели History и Console, диалог настроек | wxWidgets 3.3.4 |
| `projects/bin/cxx661-server`, `cxx661-client`, `cxx661-editor` | тонкие `main.cpp`: конфигурация → окно | — |

Компилятор — **gcc 15** (`~/toolchains/gcc-15.1.0-x86_64`), стандарты **C++23 / C17**.
Зависимости приходят через **cpm** (`build/cmake/modules/3rdparty/deps.toml`).
Проект собирают и под Linux, и под Win32 (MSVC или MinGW): код не зависит от платформы.

## Структура

```
CMakeLists.txt                  project(cxx661) → include(build/cmake/main.cmake)
build/cmake/main.cmake          подключает bootstrap и добавляет все подпроекты
build/cmake/bootstrap.cmake     стандарты, cpm-движок, Find-модули, хелперы целей
build/cmake/modules/            Find<arinc661-*>.cmake для своих библиотек
build/cmake/modules/3rdparty/   cpm init / cpm generate: deps.toml, 3rdparty.cmake, Find<dep>.cmake, рецепты lua.cmake / sol.cmake
projects/lib/*/                 самостоятельные проекты CMake (библиотеки)
tools/mcp-shim/mcp_shim.py      MCP-шим (Python, стандартная библиотека): stdio → порт редактора
projects/bin/*/                 самостоятельные проекты CMake (исполняемые файлы)
config/                         конфигурация образца оригинала (.properties, DefGraphics, DefPictures, LookAndFeel)
sampleFiles/                    образцы DF и окон оригинала (ARINC_WidgetSet1.xml, simpleWindow.xml, …)
docs/                           ARINC 661 Part 1 Supplement 8 и ARINC 661-5 (PDF) — доверенный источник
tools/gen_widget_catalog.py     генератор каталога виджетов из arincWidgets.xml
```

Каждый подпроект — самостоятельный CMake-проект. Свои зависимости он запрашивает обычным
`find_package(Boost 1.91 REQUIRED)`, `find_package(wxWidgets REQUIRED)`,
`find_package(arinc661-core REQUIRED)` и т.п. Сторонние пакеты ищет cpm (локальный архив
из `$CPM_PRELOAD` → git-тег → tarball). Свои библиотеки ищут локальные Find-модули (в
корневой сборке цель уже есть, в одиночной — `add_subdirectory`). Поэтому любой подпроект
можно собрать отдельно:

```sh
cmake -S projects/bin/cxx661-server -B out/server -G Ninja && cmake --build out/server
```

## Сборка

Что нужно: CMake ≥ 3.28, Ninja, gcc 15 (или другой C++23-компилятор), Python 3 + Jinja2
(генератор glad), утилита `cpm` и её кладовая (`cpm env`). В Linux для wxWidgets нужны
dev-пакеты GTK 3: `libgtk+3-devel` в ALT, `libgtk-3-dev` в Debian и Ubuntu.

```sh
# gcc из ~/toolchains, пресет «gcc-15» (Release, Ninja)
cmake --preset gcc-15 && cmake --build --preset gcc-15
# или явно:
cmake -S . -B out/default -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=$HOME/toolchains/gcc-15.1.0-x86_64/bin/gcc \
      -DCMAKE_CXX_COMPILER=$HOME/toolchains/gcc-15.1.0-x86_64/bin/g++
cmake --build out/default
ctest --test-dir out/default --output-on-failure    # модульные тесты (GoogleTest)
```

Результат: `out/<preset>/bin/cxx661-server`, `cxx661-client`, `cxx661-editor` и рядом с ними
`assets/` с ресурсами программ (см. «Запуск»).

Windows (x64 Native Tools Command Prompt для MSVC): `cmake --preset msvc && cmake --build --preset msvc`;
GTK там не нужен (порт wxMSW). В `CMakePresets.json` можно задать компилятор через
переменную окружения, как в пресете `gcc-15`.

**GTK3 без root.** Если dev-пакеты GTK 3 недоступны, `bootstrap.cmake` подхватит
`.local-sdk/gtk3/` (заголовки и файлы `.pc` из RPM/DEB-пакетов дистрибутива
рядом с системными `.so`), если в системе нет `gtk+-3.0`. Такой SDK есть в этой папке
на машине, где собирали проект; на другой машине он не нужен.

## Зависимости (cpm)

```sh
cpm requires list                 # что подключено
cpm add <name> <git-url> <tag>    # новая зависимость в кладовую
cpm requires add <name>           # записать её в deps.toml и перегенерировать Find-модули
cpm generate .                    # только перегенерировать
```

Проект использует wxWidgets 3.3.4, Boost 1.91 (Asio), pugixml 1.16 и tomlplusplus 3.4.
Также glad 2.0.8, glm 1.0.2, spdlog 1.17, GTest 1.18, nlohmann_json 3.12, rapidfuzz 3.3.3 и
sol2 3.5.0 (`cpm add`, заголовочный, MIT). Lua 5.4.9 — официальный архив tar
`https://www.lua.org/ftp/lua-5.4.9.tar.gz` в кладовой cpm (`DOWNLOAD_ONLY`); рецепт
`lua.cmake` собирает из него статическую `lua::lua`. Модули os, io и package в неё не входят.
Опции сборки сторонних проектов лежат в `bootstrap.cmake` (до `find_package`) и в `deps.toml`.

## Запуск

```sh
out/gcc-15/bin/cxx661-server                                   # config/arincWindowClient1.properties
out/gcc-15/bin/cxx661-client                                   # та же конфигурация
out/gcc-15/bin/cxx661-editor                                   # пустой редактор
out/gcc-15/bin/cxx661-editor sampleFiles/ARINC_WidgetSet1.xml # открыть DF
```

Если параметр `--config` не задан, программа берёт `config/arincWindowClient1.properties` из `assets/`
рядом с исполняемым файлом. Если там файла нет, она ищет его в рабочей папке и выше по дереву сборки.
Редактор тоже читает этот файл (графика, картинки, supplement). Свободный аргумент `.xml` он
открывает как DF.

**Ресурсы рядом с программами.** После сборки каждой программы CMake копирует в
`out/<preset>/bin/assets/` три каталога. `config/` — таблицы графики и файлы `.properties`.
`sampleFiles/` — образцы DF. `tools/` — `mcp-shim`. Это делает команда `POST_BUILD` в
`cxx661_add_executable` (`build/cmake/bootstrap.cmake`). Программы ищут ресурсы в `assets/` первыми,
поэтому запуск не зависит от рабочего каталога и от дерева исходников.

Относительные пути команд редактора (`df.open{path="sampleFiles/..."}`) тоже ведут от `assets/`.
Файл дерева исходников можно открыть по абсолютному пути: песочница доверяет этому дереву, пока
программа лежит внутри него. В остальных случаях добавьте каталог в `[script].dirs`.
Команда `POST_BUILD` срабатывает при компоновке программы. Если изменились только данные, обновите
копию вручную:

```sh
cmake --build --preset default --target cxx661-assets
```

Общий параметр **`--screenshot file.png`**. Программа стартует, как обычно, и рисует ~120
кадров. Затем она сохраняет картинку всех своих окон в PNG и завершает работу. Окна при
этом не забирают фокус (в Windows — ещё и позади остальных). `--frames N` меняет число кадров.

### Конфигурация (`.properties` оригинала)

Ключи совпадают с ключами эталона (`config/arincWindowClient1.properties`):

```properties
graphics=DefGraphics.xml          # таблица цветов, шрифтов, стилей линий, клиппингов
pictures=DefPictures.xml          # таблица картинок
symbols=DefSymbols.xml            # необязательно
ui=LookAndFeel.xml                # варианты UI (пункты выпадающего списка)
lf=DEFAULT                        # выбранный вариант
supplement=6                      # 2 … 8
protocol=udp                      # udp | tcp
serverInputPort=8080              # порт CDS для сообщений UA
serverOutputPort=8081             # порт UA для событий CDS
serverInputSize=50000
serverOutputSize=200
endianness=bigEndian              # | littleEndian
server.windows=../sampleFiles/simpleWindow.xml   # конфигурация дисплеев (сервер)
windowManager=windows             # windows | basic
server.background=0,0,0
server.zoomfactor=1
server.autoVisible=true
server.menus=true
server.uiCombo=true
logServerArea=true
logMaximumLines=-1
dfs=../sampleFiles/ARINC_WidgetSet1.xml          # список DF через «;» (клиент, сервер без server.windows)
client.windowLayerSet=../sampleFiles/windowLayoutsLayers.xml   # необязательно (клиент)
```

Программа читает и тот же файл в форме TOML (`supplement = 6`, `[network]` не нужен:
ключи без точки — простые, `server.windows` → `[server] windows = …`).

### Протокол

Сообщение — последовательность блоков слоёв (ARINC 661 Part 1, 4.5.4):
`A661_BEGIN_BLOCK (0xB0) | LayerIdent (uchar) | ContextNumber (ushort) | BlockSize (ulong) |
{Command}+ | A661_END_BLOCK (0xD0) | UnusedPad (24)`. Команда — `CommandId (ushort) |
CommandSize (ushort)` и тело. Команды: `A661_CMD_SET_PARAMETER` (0xCA02),
`A661_CMD_UA_REQUEST` (0xCA03), `A661_NOTIFY_WIDGET_EVENT` (0xCC01),
`A661_NOTIFY_LAYER_EVENT` (0xCC02), `A661_NOTIFY_EXCEPTION` (0xCC03). Запросы слоя:
`A661_REQ_LAYER_ACTIVE/INACTIVE` (0xDA01/0xDA02), `A661_REQ_FOCUS_ON_WIDGET` (0xDA03),
`A661_REQ_LAYER_VISIBLE` (0xDA04), `A661_REQ_CURSOR_ON_WIDGET` (0xDA05). Ошибки:
`A661_ERR_BAD_COMMAND … A661_ERR_EXTEND_ABORTED` (0xF001…0xF008). Структуры параметров
(4.5.4.5) и идентификаторы (4.6) лежат в `arinc661/core/protocol.h`. Идентификаторы
каждого виджета, его сообщения и события лежат в `catalog_data.*`; этот файл генерирует скрипт.

## Каталог виджетов

Скрипт `tools/gen_widget_catalog.py` читает `arincWidgets.xml` эталона (таблицы Part 1,
раздел 3 и 4.6) и записывает `catalog_data.h/.cpp`. Каталог содержит 85 виджетов, 911
параметров, 73 события, 33 ключевого слова протокола. У каждого элемента есть диапазон
supplement. Повторный запуск:

```sh
python3 tools/gen_widget_catalog.py \
    ~/toolchains/j661fx/1.8.3b4/j661/src/common/arinc661/common/resources/arincWidgets.xml \
    projects/lib/arinc661-core/include/arinc661/core/catalog_data.h \
    projects/lib/arinc661-core/src/catalog_data.cpp
```

## Слой команд, Lua, локальный сервер управления, MCP

Редактор `cxx661-editor` при запуске открывает локальный порт (если `[rpc].enabled`) и пишет
адрес в панель Output, на страницу приветствия и в строку состояния. Человек (панель Console),
Lua-скрипты и агенты — MCP-шим и `curl` — используют **один API** — реестр команд над открытым DF.
Меню и мышь редактора ходят через тот же реестр. Поэтому любое изменение попадает в одну историю.

### 1. Команды (`arinc661-editor-core`)

У каждой команды есть имя, параметры с типами, краткое описание, пример и список ключей `data`
ответа. Каталог виджетов задаёт допустимые значения (тип, перечислители `A661_*`, диапазон
supplement). Разделы: `df` (new, open, save, close, list, current, validate), `layers` (list, get,
add, set, delete), `widgets` (list, tree, at_point), `widget` (get, aabb, add, move, delete, rename),
`params` (list, get, set), `graphics` (colors, fonts, line_styles, clippings, blinkings, frequencies),
`history` (list, goto, а также `undo`, `redo`, псевдоним `goto`), `help` (hello, help, describe),
`screenshot`. Команда без аргументов отвечает своим описанием вместо ошибки.

Если `layer` не задан, команда берёт слой холста (`data.shown_layer` из `df.current{}`). Поэтому
примеры работают и на `sampleFiles/ARINC_WidgetSet1.xml` (слой 56), и на пустом `df.new{}`. Слой
нового DF получает свободный номер (1, если редактор ещё не открывал других DF):

```lua
df.open{path="sampleFiles/ARINC_WidgetSet1.xml"}
layers.list{}
widgets.tree{}                                   -- дерево виджетов показанного слоя
local b = widget.add{type="A661_PUSH_BUTTON"}    -- кнопка в показанный слой
param.set{widget=b.data.id, name="LabelString", value="Привет"}
screenshot{}                                      -- снимок показанного слоя
undo()
```

Команда `widget.get` читает виджет. Группа `widgets` объединяет `widgets.list`, `widgets.tree` и `widgets.at_point`.

**Границы и щуп.** `widget.aabb` возвращает описанный прямоугольник виджета вместе с потомками в
координатах слоя: `x`, `y`, `width`, `height`, `x2`, `y2`. Графический примитив ограничен своими
точками. Виджет без рамки и без детей не занимает места: `empty=true`. Текст шире рамки в границы не
входит.

`widgets.at_point{x, y}` — щуп: он перечисляет виджеты, чьи границы накрывают точку, от самого
глубокого до корня. У свободной точки ответ называет ближайший виджет в `nearest`. Так раскладка
проверяет себя: рамки корня попарно не пересекаются, а щуп в центре виджета называет его.

```lua
local a = widget.aabb{widget=1}                 -- границы виджета 1 вместе с детьми
local p = widgets.at_point{x=1000, y=1000}      -- какие виджеты накрывают точку
return a.message .. " | " .. p.message
```

### 2. История

Каждое изменение DF — запись: время, имя команды, понятное описание («виджет 25 переехал в слой 3»),
параметры, состояния до/после. `undo()` и `redo()` работают с одной записью, `undo{n=3}` — с
несколькими. `history["goto"]{index=i}` ведёт к любой записи. `history.list` — список с индексами
и текущей позицией.

Один запуск скрипта — одна запись; undo отменяет её целиком. Сохранение — тоже запись (видно,
где файл сохранился). После открытия другого файла история начинается заново. Панель **History**
показывает записи, текущую позицию (▶) и то, что вернёт redo (бледным цветом). Клик по строке ведёт
к записи. Undo/Redo в меню и на панели инструментов работают через эту же историю.

**Редактор откатывает ошибочный запуск.** Если скрипт остановился с ошибкой, редактор убирает все
его правки. История остаётся целой. Ответ несёт `rolled_back: true` и `undone` — список команд,
которые успели изменить DF. Ветка redo тоже встаёт на место.

Параметр `keep_changes=true` команды `eval_script` оставляет правки. Тогда ответ называет
`history_entry`, перечисляет `kept` и подсказывает «undo() вернёт всё». DF, который скрипт создал
через `df.new`, остаётся открытым. Запись о сохранении (`df.save`) тоже остаётся: файл на диске уже
новый, поэтому у DF стоит отметка об изменении.

### 3. Lua (`arinc661-script`)

Привязка к C++ — **sol2 3.5.0**: заголовочная (MIT), работает под gcc-15 и MSVC, поддерживает
Lua 5.4. `state_view` открывает только нужные стандартные библиотеки и позволяет задать свой
аллокатор памяти. LuaBridge и selene не дают ничего сверх этого.

Каждая команда реестра — Lua-функция с тем же именем: `widget.add{type="A661_PUSH_BUTTON"}`,
`describe("A661_PUSH_BUTTON")`, `history.list()`. Песочница: без `os`, `io`, `require`, `load`,
`debug`, `package` (их кода нет даже в библиотеке). Лимиты инструкций (`lua_sethook`, счётчик
считает каждую инструкцию), времени и памяти задают в `[script]`; ответ `eval_script` несёт
`instructions` и `instruction_limit`. Скрипт не трогает GUI: он идёт в основном потоке через очередь
событий, а сам работает в рабочем потоке. `print`, ошибки и предупреждения попадают в лог
выполнения. В Lua `goto` — ключевое слово языка: пишите `history["goto"]{index=0}`.

Модальное окно может занять основной поток дольше, чем `call_timeout_ms`. Тогда команда отвечает
кодом `TIMEOUT` с подписью и подсказкой, а не пустым значением. Задачи, которые поток выполнит
позже, держат свои копии данных: поздний ответ ничего не портит.

### 4. Сервер (`arinc661-rpc`)

JSON-RPC 2.0 over HTTP на `127.0.0.1` (Boost.Asio, nlohmann_json). Если порт занят, сервер
берёт следующий из `fallback_ports`. Методы: `hello`, `help {topic}`, `describe {name}`,
`eval_script {source, name?, keep_changes?}`, `screenshot {layer?, rect?, scale?}`, а также любая
команда реестра по имени (`widget.add` ...). Запросы обрабатывает поток GUI (через очередь); ответ
идёт после выполнения.

```sh
curl -s -X POST http://127.0.0.1:8661/ -H 'Content-Type: application/json' \
     -d '{"jsonrpc":"2.0","id":1,"method":"hello"}'
curl -s -X POST http://127.0.0.1:8661/ -H 'Content-Type: application/json' \
     -d '{"jsonrpc":"2.0","id":2,"method":"eval_script","params":{"source":"local r = widget.add{type=\"A661_PUSH_BUTTON\"}\nreturn r.data.id"}}'
curl -s -X POST http://127.0.0.1:8661/ -H 'Content-Type: application/json' \
     -d '{"jsonrpc":"2.0","id":3,"method":"screenshot","params":{"rect":[0,0,4000,2500],"scale":0.3}}' | head -c 300
```

**Снимок.** `screenshot{rect=[x, y, w, h], scale}` рисует прямоугольник слоя вне экрана в картинку
ровно `w·scale × h·scale` пикселей (например, `[0, 0, 4000, 2500]` при `scale=0.3` — 1200 × 750);
пиксели — содержимое прямоугольника. Без `rect` — весь слой, без `scale` — натуральный размер
холста. Если прямоугольник выходит за границы слоя, редактор обрезает его. Слишком большой
масштаб редактор уменьшает. Оба случая приходят в `warnings`.

Если `scale` задан явно, шрифт растёт как физический размер (10000 единиц = 100 мм = 378 px при
96 dpi). Редактор подгоняет его под ширину надписи. Сетка и выделение в снимок не входят.
Ответ: `width`, `height`, `rect` (снятый прямоугольник), `scale`, `png_base64`, `data_uri`.

### 5. Графика: цвета, шрифты, стили линий

Таблицы `DefGraphics.xml` доступны агенту: `describe("colors")`, `describe("fonts")`,
`describe("line_styles")` (также `clippings`, `blinkings`, `frequencies`) и команды
`graphics.colors{}`, `graphics.fonts{}`, `graphics.line_styles{}` с фильтром `name`. Запись цвета:
`index`, `name`, `rgb`, `hex`. `describe("colors.red")` описывает одну запись.

`param.set`, `widget.add` (через `params`) принимают и имя, и индекс: `value="red"` или `value=4`.
Ответ `param.set` называет оба значения в `resolved` (`index`, `name`, `rgb`); `params.list`,
`param.get` и `widget.get` возвращают то же для каждого параметра-ссылки. Неизвестное имя —
ошибка `BAD_VALUE` с ближайшими именами таблицы. У интерактивных виджетов supplement 6 нет
`ColorIndex` (их вид задаёт StyleSet); параметр есть у графических примитивов (`A661_GP_RECTANGLE`,
`A661_GP_LINE`, ...). StyleSet остаётся числом: таблицы стилей в `DefGraphics.xml` нет.

Примеры и `next` таблиц графики указывают на виджет с нужным параметром. Это виджет слоя холста
(`param.set{widget=55, name="Font", value="default"}`) или новый виджет нужного типа
(`local w = widget.add{type="A661_GP_RECTANGLE"}` ...). В каталоге supplement 6 у стилей линий нет
параметра виджета. Поэтому `describe("line_styles")` говорит прямо: таблицу читают, но ни один
параметр её не использует. Ответ предлагает `graphics.line_styles{name="dotted"}`.

Параметр можно описать и без типа виджета: `describe("StyleSet")`, `describe("PosX")`,
`describe("ColorIndex")`. Ответ даёт описание параметра, число типов с ним и первые типы
(`data.widgets`, `data.widget_count`). Пример берёт простой тип (для `ColorIndex` —
`A661_GP_RECTANGLE`).

### 6. MCP-шим (`tools/mcp-shim/mcp_shim.py`)

Это один Python-скрипт без зависимостей, кроме стандартной библиотеки. Он говорит по MCP через
stdio и передаёт все вызовы на порт редактора. Инструменты: `eval_script` (`source`, `name?`,
`keep_changes?`), `help`, `describe`, `screenshot` (`layer`, `rect`, `scale`; ответ — текст JSON и
картинка PNG). В `initialize` он возвращает то же приветствие в поле `instructions`. Адрес задают
аргументом `--port`/`--url` или переменной `CXX661_RPC_URL`/`CXX661_PORT` (по умолчанию
`http://127.0.0.1:8661`). Токен — `--token`/`CXX661_TOKEN`.

Подключение к opencode (кнопка «Copy MCP config» в Edit → Settings копирует готовую запись):

```sh
opencode mcp add cxx661-editor --global -- python3 /путь/к/app/tools/mcp-shim/mcp_shim.py --port 8661
opencode mcp list
```

или в `~/.config/opencode/opencode.json(c)`:

```jsonc
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "cxx661-editor": {
        "type": "local",
        "command": ["python3", "/путь/к/app/tools/mcp-shim/mcp_shim.py", "--port", "8661"],
        "protocol": "legacy"
      }
    }
  }
}
```

Проверка без агента: `python3 tools/mcp-shim/mcp_shim.py --hello`.

### 7. Ответы и подсказки

Каждый ответ объясняет, что произошло, и ведёт к следующему шагу. Успех: `{ok: true, data,
message, warnings?, next}`. Ошибка: `{ok: false, code, message, hint, suggest?, next?}`. Те же
поля у ошибки интерпретатора Lua, у таймаута и у лимита. `suggest` — «возможно, вы имели в виду»
(до 3 имён по нечёткому совпадению: команды, группы, виджеты, параметры, ключи таблицы). `next` —
1–2 вероятных вызова. `describe("команда")` перечисляет ключи `data` и их типы (`data: [{name,
type, description, optional?}]`), `describe()` без аргумента — обзор разделов.

Ошибка команды — опечатка в типе виджета:

```json
{"ok":false,"code":"NOT_FOUND",
 "message":"типа виджета 'A661_POP_BUTON' нет в каталоге (supplement 6); возможно, вы имели в виду A661_PUSH_BUTTON, A661_POP_UP_MENU_BUTTON или A661_TOGGLE_BUTTON",
 "hint":"перечень виджетов: widgets.list{filter=\"A661_POP_BUTON\"}",
 "suggest":["A661_PUSH_BUTTON","A661_POP_UP_MENU_BUTTON","A661_TOGGLE_BUTTON"],
 "next":[{"call":"widgets.list{filter=\"A661_POP_BUTON\"}","why":"перечень виджетов"},
         {"call":"describe(\"A661_PUSH_BUTTON\")","why":"пример описания типа"}]}
```

Ошибка Lua — несуществующее поле группы (`widgets.get` вместо `widget.get`):

```json
{"ok":false,"code":"RUNTIME","line":1,
 "message":"[string \"script\"]:1: attempt to call a nil value (field 'get')\nstack traceback: ...",
 "hint":"команды 'widgets.get' нет; у группы widgets есть: widgets.list, widgets.tree; возможно, вы имели в виду widget.get",
 "suggest":["widget.get"],
 "next":[{"call":"describe(\"widget.get\")","why":"параметры команды"}],
 "rolled_back":false,"undone":[]}
```

Ошибка Lua — не тот ключ таблицы. Lua не считает ошибкой чтение ключа, которого нет в таблице. Поэтому
такое чтение приходит предупреждением. Если nil дальше используют, ошибка называет ключ и
перечисляет остальные:

```json
{"ok":true,"data":{},"warnings":[{"param":"layer",
 "message":"у таблицы (результат df.current) нет ключа 'layer'; ключи: name, file, layers, shown_layer, modified, new, history",
 "correct":"name","suggest":["layers"]}],"message":"скрипт выполнен: DF не изменён"}
```

```json
{"ok":false,"code":"RUNTIME","line":3,
 "message":"[string \"script\"]:3: attempt to index a nil value (local 'x')\nstack traceback: ...",
 "hint":"у таблицы (результат df.current) нет ключа 'layer' (строка 2); ключи: name, file, layers, shown_layer, ...",
 "suggest":["layers"],
 "next":[{"call":"describe(\"df.current\")","why":"ключи data команды"}]}
```

Неверное число аргументов у команды отвечает подписью; у функции стандартной библиотеки — её
сигнатурой:

```json
{"ok":false,"code":"BAD_PARAM","line":1,
 "message":"[string \"script\"]:1: undo: ожидается один аргумент — таблица {имя = значение}, получено 3 аргумент(а)",
 "hint":"сигнатура: undo{n?}","suggest":["n"],
 "next":[{"call":"describe(\"undo\")","why":"параметры команды"}]}
```

```json
{"ok":false,"code":"RUNTIME","line":2,
 "message":"[string \"script\"]:2: wrong number of arguments to 'insert'",
 "hint":"проверьте аргументы функции 'insert' (неверное число аргументов); ожидает: table.insert(list, [pos,] value)"}
```

Команда приняла аргумент, но не применила его (у `A661_GP_LINE` нет `PosX`). Такой аргумент
приходит предупреждением, а не тишиной:

```json
{"ok":true,"data":{"layer":56,"id":200,"name":"line","type":"A661_GP_LINE", "...":"..."},
 "warnings":[{"param":"x","message":"тип A661_GP_LINE не имеет параметра PosX: аргумент x не применён; у типа есть PosXStart, PosXEnd — задайте их в params или param.set","correct":"PosXStart","suggest":["PosXStart","PosXEnd"]},
             {"param":"y","message":"... PosY ...","correct":"PosYStart","suggest":["PosYStart","PosYEnd"]}],
 "message":"добавлен виджет line (200, A661_GP_LINE) в слой 56"}
```

Цвет по имени — ответ называет индекс и имя:

```json
{"ok":true,"data":{"layer":56,"widget":5,"name":"ColorIndex","raw":"blue","value":9,
                   "resolved":{"index":9,"name":"blue","rgb":[0,0,255]}},
 "message":"параметр ColorIndex виджета 5 = blue (Color 9, blue)"}
```

Неизвестное имя цвета:

```json
{"ok":false,"code":"BAD_VALUE",
 "message":"значение 'yelow' не подходит для параметра ColorIndex виджета A661_GP_RECTANGLE (Color); возможно, вы имели в виду yellow",
 "hint":"допустимые значения: имя из таблицы или индекс; таблица цветов: describe(\"colors\") или graphics.colors{}",
 "suggest":["yellow"],
 "next":[{"call":"describe(\"colors\")","why":"имена и индексы таблицы"},
         {"call":"describe(\"A661_GP_RECTANGLE.ColorIndex\")","why":"описание параметра"}]}
```

У кнопки нет `ColorIndex`. Ответ называет типы, где параметр есть, и рабочий вызов. Ни один `next`
не ведёт обратно к той же ошибке:

```json
{"ok":false,"code":"NOT_FOUND",
  "message":"у виджета A661_PUSH_BUTTON нет параметра 'ColorIndex'; параметр есть у A661_GP_RECTANGLE, A661_SYMBOL или A661_SYMBOL_ANIMATED (всего 11 типов)",
  "hint":"параметры виджета: params.list{widget=51}; параметр 'ColorIndex' есть у A661_GP_RECTANGLE, ...: describe(\"A661_GP_RECTANGLE.ColorIndex\")",
  "next":[{"call":"describe(\"A661_GP_RECTANGLE.ColorIndex\")","why":"описание параметра"},
          {"call":"local w = widget.add{type=\"A661_GP_RECTANGLE\"}\nparam.set{widget=w.data.id, name=\"ColorIndex\", value=\"red\"}","why":"добавить виджет типа, у которого есть этот параметр"},
          {"call":"params.list{widget=51}","why":"параметры виджета"}]}
```

Ошибочный скрипт — редактор откатил правки, история цела:

```json
{"ok":false,"code":"NOT_FOUND","line":3,
 "message":"[string \"script\"]:3: типа виджета 'A661_POP_BUTON' нет в каталоге ...; возможно, вы имели в виду A661_PUSH_BUTTON ...",
 "hint":"перечень виджетов: widgets.list{filter=\"A661_POP_BUTON\"}; скрипт остановлен после правок (widget.add, param.set); редактор откатил эти правки, история осталась целой",
 "suggest":["A661_PUSH_BUTTON"],
 "rolled_back":true,"undone":["widget.add","param.set"],"history_entry":null,
 "instructions":87,"instruction_limit":100000000,"elapsed_ms":12,
 "next":[{"call":"history.list()","why":"история осталась целой"},
         {"call":"widgets.list{filter=\"A661_POP_BUTON\"}","why":"перечень виджетов"}]}
```

Тот же скрипт с `keep_changes=true`:

```json
{"ok":false,"code":"NOT_FOUND","line":3,"message":"...","rolled_back":false,
 "kept":["widget.add","param.set"],"history_entry":0,
 "hint":"...; правки скрипта остались (widget.add, param.set), запись истории 0; undo() вернёт всё",
 "next":[{"call":"widgets.list{filter=\"A661_POP_BUTON\"}","why":"перечень виджетов"},
         {"call":"undo()","why":"вернуть всё, что изменил скрипт"}]}
```

Лимит инструкций и занятый основной поток:

```json
{"ok":false,"code":"LIMIT","line":2,"message":"[string \"script\"]:2: превышен лимит инструкций Lua (5000); разбейте скрипт на части",
 "hint":"лимит инструкций instruction_limit = 5000; разбейте скрипт на части или поднимите его в настройках [script]. Выполнено 5001",
 "instructions":5001,"instruction_limit":5000,"rolled_back":false,"undone":[]}
```

```json
{"ok":false,"code":"TIMEOUT",
 "message":"главный поток не ответил за 5000 мс: команда widget.add не выполнена (открыто модальное окно?)",
 "hint":"сигнатура: widget.add{layer?, type, parent?, before?, after?, x?, y?, name?, id?, params?}; закройте модальное окно и повторите",
 "next":[{"call":"history.list{}","why":"история не изменилась этой командой"}]}
```

### 8. Консоль

Панель **Console** редактора — многострочный ввод Lua (выделение запускают отдельно), кнопка Run
(Ctrl+Enter), лог с `print`, ошибками, предупреждениями и подсказками. У неё тот же интерпретатор
и те же функции, что у `eval_script`. Пока скрипт идёт, мышь не меняет документ (запись истории
остаётся целой). Ошибочный запуск редактор откатывает, и консоль пишет об этом.

### 9. Настройки

Настройки лежат в `<config>/cxx661/settings.toml` (XDG_CONFIG_HOME / APPDATA; переменная
`CXX661_SETTINGS` заменяет путь). Формат `.properties` оригинала тот же. Edit → Settings открывает
диалог с этими полями и кнопкой «Copy MCP config».

```toml
[rpc]
enabled = true
host = "127.0.0.1"
port = 8661
fallback_ports = [8662, 8663, 8664, 8665]
token = ""

[script]
dirs = []                        # каталоги, где скрипты могут открывать/сохранять файлы (пусто — корень приложения)
instruction_limit = 100000000
time_limit_ms = 2000
call_timeout_ms = 5000
```

### 10. Проверка

`ctest` проверяет реестр: описания, аргументы, подсказки, ключи `data`. История: undo, redo, n
шагов, goto, скрипт одной записью, запись о сохранении, отмена запуска, возврат ветки redo.
Графика: таблицы, цвет по имени и по индексу, неизвестное имя. Предупреждения для x/y. Песочница:
запрет функций, точный счётчик инструкций, лимиты инструкций, времени и памяти. Подсказки для
ошибок Lua: nil-поле, не тот ключ, неверное число аргументов.

Таймаут: основная очередь не отвечает. Разбор JSON-RPC: одиночный, пакет, ошибки. Сервер по
настоящему HTTP: токен, занятый порт, перезапуск, `keep_changes`. Все примеры реестра, приветствия
(`hello` → `data.start`) и таблиц графики идут скриптом на новом DF и на образце. Параметр, которого
у виджета нет: ответ называет типы с ним и рабочий вызов; `describe` знает имя параметра без типа.
Самопроверки без экрана пишут каждую строку в Output и на стандартный вывод:

```sh
CXX661_SMOKE=rpc      out/default/bin/cxx661-editor --screenshot shots/rpc.png
CXX661_SMOKE=feedback out/default/bin/cxx661-editor --screenshot shots/feedback.png
CXX661_SMOKE=layout   out/default/bin/cxx661-editor --screenshot shots/layout.png
CXX661_SMOKE=grid     out/default/bin/cxx661-editor --screenshot shots/grid.png
CXX661_SMOKE=keys     out/default/bin/cxx661-editor --screenshot shots/keys.png
```

Скрипт `tools/check_examples.py` проверяет примеры README и приветствия (`hello` → `data.start`).
Он отправляет вызовы в редактор тем же путём, что агент через MCP-шим:

```sh
python3 tools/check_examples.py --port 8661     # каждый пример на образце и на пустом df.new{}
```

`rpc` открывает порт и вызывает hello и describe (с опечаткой — подсказка). Затем он открывает
`sampleFiles/ARINC_WidgetSet1.xml` и выполняет скрипт (добавить виджет, изменить параметр, print).
Дальше идут undo, redo, ошибка с подсказкой и снимок слоя.

`feedback` идёт тем же путём, что и MCP-шим, и проверяет новое. Скрипт с ошибкой в середине:
`rolled_back`, `undone`. Тот же скрипт с `keep_changes`. Несуществующее поле: `suggest`. Не тот ключ
таблицы: `warnings`, затем `hint` с ключами. Неверное число аргументов.

Снимок прямоугольника `[0, 0, 4000, 2500]` масштаба `scale=0.3` содержит ровно 1200 × 750 пикселей. В картинке есть кнопка: тёмные
пиксели надписи и рамок на светлом фоне слоя, а не пустая картинка. Саму картинку редактор сохраняет
рядом со снимком окна: `shots/feedback-rect.png` — посмотрите её глазами. Дальше идут
`describe("colors")`, цвет по имени (`param.set`, `params.list`), неизвестное имя цвета, ключи `data`
в describe и предупреждение для x/y у `A661_GP_LINE`. Редактор пишет строку `smoke: feedback ok` в Output
и на стандартный вывод.

`grid` открывает образец и ведёт себя как клавиатура: открывает редактор строки, вводит текст, нажимает Enter.
Через таблицу она меняет ширину и имя слоя, PosX, надпись и имя виджета. Неверные значения не вступают
в силу, строка состояния называет причину. Значение без Enter вступает в силу, когда выделение уходит
в другое место. Delete в редакторе строки не удаляет виджет. Проверка сообщает `smoke: grid ok`.

`keys` повторяет сценарий человека: новый DF, новая кнопка A661_PUSH_BUTTON, затем SizeX, SizeY, PosX и PosY в панели Properties.
Щелчки и клавиши редактор получает через GTK, как с настоящей мыши и клавиатуры.
Щелчок по значению открывает редактор строки и выделяет текст, цифры заменяют его.
Другой элемент и снова кнопка: строки показывают новые значения, холст рисует кнопку на новом месте.
Значение без Enter вступает в силу при переходе на другую вкладку и при сохранении по Ctrl+S.
Проверка сообщает `smoke: keys ok` и сохраняет картинку холста рядом со снимком окна: `shots/keys-canvas.png`.

## Cargo-мостик для Craft Anything

Craft Anything автоматически собирает и проверяет только Cargo-проекты. Поэтому рядом лежат
`Cargo.toml`, `build.rs` и `src/main.rs`. `cargo build` вызывает CMake (gcc-15, если он есть) и
собирает `out/default/bin/*`. Исполняемый файл `cxx661` запускает `cxx661-editor` и передаёт
ему все аргументы (также `--screenshot`). Если вызов не называет файл, редактор открывает образец
`sampleFiles/ARINC_WidgetSet1.xml`: рисунок-образец проекта показывает редактор с ним. Переменная
`CXX661_PROGRAM=cxx661-server` запускает другую программу инструментария. Сам порт — чистый
CMake/cpm; мостик можно удалить без последствий для проекта.

## Возможности порта

* Конфигурация `.properties` оригинала (сервер, клиент, редактор), `network.xml`,
  `windowsLayersSet.xml`; графика (`graphicConfig`), картинки, символы, `cockpit.xml`.
* Загрузка DF XML (`a661_df` → `a661_layer` → `a661_widget` → `model`/`arrayprop`/
  `structprop`; редактор сохраняет и расширения), обратная запись DF (редактор).
* Каталог виджетов Supplements 2–8 из определений эталона. Загрузчик и протокол проверяют
  значения. Перечислители: `A661_TRUE`, `A661_CENTER`, ….
* Протокол Part 1 4.5.4: блоки, команды, все структуры параметров (также массивы, `POS_XY`
  и буферы параметров), обе записи байт (big/little-endian), уведомления об ошибках.
* Среда выполнения CDS: установка параметров, запросы слоя, фокус. События от нажатий: кнопки,
  переключатели, чекбоксы, multi-state, слайдеры, edit box, combo box, scroll list.
* Отрисовка в OpenGL 3.3 Core через реентерабельный glad. Панели: вкладки, маска, трансляция,
  вращение, контейнеры, которые показывают одного потомка, scroll panel. Надписи: шрифты из
  таблицы, поворот. Кнопки всех видов, чекбоксы, слайдеры, edit box, combo box, scroll list.
  Векторные символы (все `A661_SYMBOL_DEFN_*`), картинки, графические примитивы (линия,
  полярная линия, прямоугольник, треугольник, дуга круга/эллипса, корона, полилиния),
  numeric readout.
* Сервер «ARINC 661 Server»: панель инструментов (Start/Stop слушателя, адрес канала,
  выбор Look & feel, снимок окна), каждый дисплей `server.windows` — причаливаемая панель
  wxAUI (её можно отцепить на второй монитор), журнал сервера и строка состояния
  (состояние соединения, число дисплеев и слоёв).
* Клиент «ARINC 661 Client»: панель инструментов (Open DF, поле адреса CDS `udp://host:port`
  с историей, Connect/Disconnect, Clear), панели «Layers & widgets» (дерево с фильтром),
  элемент под тестом (заголовок, список сообщений/запросов с фильтром, содержание
  «Property | Value», «Add to outbox»), «Outbox» (очередь сообщений, Send/Remove/Clear)
  и «Communication log» — журнал обмена сообщениями с CDS.
* Редактор «ARINC 661 Editor». Меню File / Edit / View / Runtime / Help: иконки и клавиши
  (Ctrl+N/O/W/S, Ctrl+Z/Y, Del, Ctrl+F, Ctrl+G, Ctrl+0/-/+, F5/F6). Панель инструментов.
  Причаливаемые панели: «Widgets» (дерево с колонками Widget/Type/ID и фильтром), «Properties»
  (группы Identification / Layout / Appearance / Parameters; подсказка по строке возникает у
  курсора) и «Output» (таблица уровня/времени/источника, фильтр по уровню, сохранение в файл).
  Вкладки DF с кнопкой закрытия, окно приветствия с последними файлами, строка состояния
  (координаты курсора в единицах слоя, масштаб). Когда DF несколько, команды действуют
  на файл активной вкладки.

  Панель «Properties» занимает большую долю правого края, и таблица заполняет её целиком.
  В строках таблицы редактор меняет параметры виджета и свойства слоя (Name, AppliID, Width, Height,
  ContextNumber). Правку применяет командный слой: он сразу обновляет холст, дерево и историю.
  Строки позиции и размера лежат в группе Layout сразу после Identification.

  Значение вступает в силу по клавише Enter или при переходе выделения в другое место.
  Значение без Enter редактор применяет и перед переходом на другую вкладку, и перед сохранением файла.
  Undo сразу после ввода отменяет этот ввод.
  Таблица отвергает неверное значение и возвращает старое, а причина идёт в строку состояния и в Output.

  Стрелки, Delete и Esc действуют на выделение, только если фокус стоит в дереве или на холсте.
  В таблице свойств, истории, консоли и фильтре эти клавиши правят текст.

  На холсте: выбор и перетаскивание виджетов
  (с привязкой к сетке). Правая кнопка открывает контекстное меню создания/удаления в точке
  клика. Ctrl+колесо — масштаб вокруг курсора, средняя кнопка — прокрутка, стрелки — сдвиг
  виджета под выделением; Undo/Redo. Диалог «New widget» — таблица типов с поиском и фильтром
  по категории.
* Слой команд с историей (панель History). Lua внутри редактора с песочницей (панель Console).
  Локальный сервер управления JSON-RPC 2.0 over HTTP: hello, help, describe, eval_script,
  screenshot, любые команды; подсказки «возможно, вы имели в виду» и «что вызвать дальше».
  Настройки TOML с диалогом и кнопкой «Copy MCP config». MCP-шим на Python для агентов
  (`tools/mcp-shim/mcp_shim.py`).
* Редактор помнит раскладку панелей (wxAUI, живое изменение размеров, прозрачная подсказка при
  перетаскивании) между запусками (`~/.config/cxx661.conf` на Linux, в реестре на Windows).
  View → Reset layout сразу возвращает расположение по умолчанию. Каждая панель имеет
  постоянное имя, также центральная (вкладки DF редактора, элемент клиента). Поэтому старая
  раскладка не прячет панель, которой в ней нет. Самопроверка:
  `CXX661_SMOKE=layout cxx661-editor --screenshot x.png` пишет в Output «layout restored: … =true»
  (восстановление раскладки, запись без центральной панели, сброс).

  По умолчанию панель Properties получает 65 % высоты правого края, панель History — 35 %.
  Раскладка хранит номер правил расстановки. Раскладка прошлых сборок с равными долями получает
  новую долю, если разделитель между панелями не двигали. Переменная
  `CXX661_LAYOUT=@~/.config/cxx661.conf` показывает раскладку из файла настроек и в снимке без экрана.
  Такая проверка читает файл настроек и ничего в него не пишет.

## Отличия от оригинала и открытые вопросы

* Внешний вид виджетов — нейтральный стиль кабины. Таблицы стилей Look and Feel оригинала
  (Swing CSS, synth2, JavaFX CSS) редактор не интерпретирует. Список UI он читает и даёт выбрать
  пункт, но вид от этого не меняет.
* В порт не перенесли Java-плагины (Scenario, Scripting, Debug Tools) и редактор Set Background /
  Convert / Align-Distribute / Settings. Маски-клиппинги работают только прямоугольные. Элементы
  карт (`A661_MAP*`) — пока просто контейнеры. Для binary DF редактор читает и пишет XML.
  Анимации Supplement 6 тоже ждут очереди.
* Отрисовка — C++ (OpenGL), а не Swing/JavaFX; шрифты — системные через wxWidgets.
* Java-специфику оригинала (модули, подключаемые jar, applet) не переносили.
