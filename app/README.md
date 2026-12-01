# j661 — инструментарий ARINC 661 на C++23

Порт Java-инструментария ARINC 661 (`~/toolchains/j661fx`, j661 1.8.3b4) на современный
C/C++ стек: три программы — **сервер** (симулятор кабинной системы отображения, CDS),
**клиент** (тестовое приложение UA, шлёт команды виджетам) и **редактор** файлов
определений (DF), с общей библиотекой бизнес-логики, отделённой от интерфейса.

| Слой | Что это | Технологии |
|---|---|---|
| `projects/lib/arinc661-core` | модель (слои, виджеты, символы, картинки, таблицы цветов и шрифтов), каталог виджетов ARINC 661 (Supplements 2–8), чтение/запись DF XML, двоичный протокол UA ↔ CDS (Part 1, 4.5.4), среда выполнения CDS, конфигурация `.properties` | pugixml, tomlplusplus, spdlog |
| `projects/lib/arinc661-net` | TCP-сервер, UDP, TCP/UDP-клиенты, кадрирование сообщений | Boost.Asio |
| `projects/lib/arinc661-gl` | **реентерабельный glad** (режим `MX`: указатели функций — поля структуры `GladGLContext`, не глобалы), OpenGL 3.3 Core | glad 2.0.8 из кладовой cpm |
| `projects/lib/arinc661-render` | отрисовка слоёв/виджетов в OpenGL 3.3 Core | glm, spdlog |
| `projects/lib/arinc661-ui-wx` | окна, панели, канва `wxGLCanvas`, растеризация текста и картинок через wxWidgets | wxWidgets 3.3.4 |
| `projects/bin/j661-server`, `j661-client`, `j661-editor` | тонкие `main.cpp`: конфигурация → окно | — |

Компилятор — **gcc 15** (`~/toolchains/gcc-15.1.0-x86_64`), стандарты **C++23 / C17**.
Зависимости подключаются через **cpm** (`build/cmake/modules/3rdparty/deps.toml`).
Код кроссплатформенный: тот же CMake-проект собирается под Win32 (MSVC или MinGW).

## Структура

```
CMakeLists.txt                  project(j661) → include(build/cmake/main.cmake)
build/cmake/main.cmake          подключает bootstrap и добавляет все подпроекты
build/cmake/bootstrap.cmake     стандарты, cpm-движок, Find-модули, хелперы целей
build/cmake/modules/            Find<arinc661-*>.cmake для своих библиотек
build/cmake/modules/3rdparty/   cpm init / cpm generate: deps.toml, 3rdparty.cmake, Find<dep>.cmake
projects/lib/*/                 самостоятельные проекты CMake (библиотеки)
projects/bin/*/                 самостоятельные проекты CMake (исполняемые файлы)
config/                         конфигурация образца оригинала (.properties, DefGraphics, DefPictures, LookAndFeel)
sampleFiles/                    образцы DF и окон оригинала (ARINC_WidgetSet1.xml, simpleWindow.xml, …)
docs/                           ARINC 661 Part 1 Supplement 8 и ARINC 661-5 (PDF) — доверенный источник
tools/gen_widget_catalog.py     генератор каталога виджетов из arincWidgets.xml
```

Каждый подпроект — законченный CMake-проект: свои зависимости он берёт обычным
`find_package(Boost 1.91 REQUIRED)`, `find_package(wxWidgets REQUIRED)`,
`find_package(arinc661-core REQUIRED)` и т.п. Поиск сторонних пакетов переопределяет
cpm (локальный архив из `$CPM_PRELOAD` → git-тег → tarball), поиск своих библиотек —
локальные Find-модули (в корневой сборке цель уже есть, в одиночной — `add_subdirectory`).
Поэтому любой подпроект собирается и сам по себе:

```sh
cmake -S projects/bin/j661-server -B out/server -G Ninja && cmake --build out/server
```

## Сборка

Что нужно: CMake ≥ 3.28, Ninja, gcc 15 (или другой C++23-компилятор), Python 3 + Jinja2
(генератор glad), утилита `cpm` и её кладовая (`cpm env`). В Linux для wxWidgets нужны
dev-пакеты GTK 3 (в ALT: `libgtk+3-devel`; в Debian/Ubuntu: `libgtk-3-dev`).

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

Результат: `out/<preset>/bin/j661-server`, `j661-client`, `j661-editor`.

Windows (x64 Native Tools Command Prompt для MSVC): `cmake --preset msvc && cmake --build --preset msvc`;
GTK там не нужен (порт wxMSW). В `CMakePresets.json` можно задать компилятор через
переменную окружения, как в пресете `gcc-15`.

**GTK3 без root.** Если dev-пакеты GTK 3 недоступны, `bootstrap.cmake` подхватит
`.local-sdk/gtk3/` (заголовки и `.pc`-файлы, развёрнутые из RPM/DEB-пакетов дистрибутива
рядом с системными `.so`), как только в системе нет `gtk+-3.0`. Такой SDK лежит в этой
папке для машины, где собирался проект; на другой машине он не нужен.

## Зависимости (cpm)

```sh
cpm requires list                 # что подключено
cpm add <name> <git-url> <tag>    # новая зависимость в кладовую
cpm requires add <name>           # записать её в deps.toml и перегенерировать Find-модули
cpm generate .                    # только перегенерировать
```

Подключены: wxWidgets 3.3.4, Boost 1.91 (Asio), pugixml 1.16, tomlplusplus 3.4, glad 2.0.8,
glm 1.0.2, spdlog 1.17, GTest 1.18. Опции сборки сторонних проектов задаются в
`bootstrap.cmake` (до `find_package`) и продублированы в `deps.toml`.

## Запуск

```sh
out/gcc-15/bin/j661-server                                   # config/arincWindowClient1.properties
out/gcc-15/bin/j661-client                                   # та же конфигурация
out/gcc-15/bin/j661-editor                                   # пустой редактор
out/gcc-15/bin/j661-editor sampleFiles/ARINC_WidgetSet1.xml # открыть DF
```

Без `--config` берётся `config/arincWindowClient1.properties` из рабочей папки или рядом
с программой (`<программа>/../../config/` в дереве сборки). Редактор тоже читает этот файл
(графика, картинки, supplement), а свободный аргумент `.xml` открывает как DF.

Общий параметр **`--screenshot file.png`**: программа стартует как обычно, рисует ~120 кадров,
сохраняет картинку всех своих окон в PNG и завершается; окна при этом не забирают фокус
(в Windows — ещё и позади остальных). `--frames N` меняет число кадров.

### Конфигурация (`.properties` оригинала)

Ключи те же, что у эталонного инструментария (`config/arincWindowClient1.properties`):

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

Тот же файл в форме TOML (`supplement = 6`, `[network]` не нужен: ключи без точки —
простые, `server.windows` → `[server] windows = …`) тоже читается.

### Протокол

Сообщение — последовательность блоков слоёв (ARINC 661 Part 1, 4.5.4):
`A661_BEGIN_BLOCK (0xB0) | LayerIdent (uchar) | ContextNumber (ushort) | BlockSize (ulong) |
{Command}+ | A661_END_BLOCK (0xD0) | UnusedPad (24)`; команда — `CommandId (ushort) |
CommandSize (ushort) | содержимое`. Команды: `A661_CMD_SET_PARAMETER` (0xCA02),
`A661_CMD_UA_REQUEST` (0xCA03), `A661_NOTIFY_WIDGET_EVENT` (0xCC01),
`A661_NOTIFY_LAYER_EVENT` (0xCC02), `A661_NOTIFY_EXCEPTION` (0xCC03); запросы слоя
`A661_REQ_LAYER_ACTIVE/INACTIVE` (0xDA01/0xDA02), `A661_REQ_FOCUS_ON_WIDGET` (0xDA03),
`A661_REQ_LAYER_VISIBLE` (0xDA04), `A661_REQ_CURSOR_ON_WIDGET` (0xDA05); ошибки
`A661_ERR_BAD_COMMAND … A661_ERR_EXTEND_ABORTED` (0xF001…0xF008). Структуры параметров
(4.5.4.5) и идентификаторы (4.6) — в `arinc661/core/protocol.h`; идентификаторы каждого
виджета, его сообщения и события — в сгенерированном каталоге `catalog_data.*`.

## Каталог виджетов

`catalog_data.h/.cpp` генерируется из `arincWidgets.xml` эталонной реализации (таблицы
Part 1, раздел 3 и 4.6): 85 виджетов, 911 параметров, 73 события, 33 ключевого слова
протокола, с диапазонами supplement. Перегенерация:

```sh
python3 tools/gen_widget_catalog.py \
    ~/toolchains/j661fx/1.8.3b4/j661/src/common/arinc661/common/resources/arincWidgets.xml \
    projects/lib/arinc661-core/include/arinc661/core/catalog_data.h \
    projects/lib/arinc661-core/src/catalog_data.cpp
```

## Cargo-мостик для Craft Anything

Craft Anything умеет автоматически собирать и проверять только Cargo-проекты, поэтому рядом
лежат `Cargo.toml`, `build.rs` и `src/main.rs`: `cargo build` вызывает CMake (gcc-15, если найден)
и собирает `out/default/bin/*`, а исполняемый файл `j661` просто запускает настоящий
`j661-server`, передавая ему все аргументы (включая `--screenshot`). Сам порт — чистый CMake/cpm;
мостик можно удалить без последствий для проекта.

## Что реализовано

* Конфигурация `.properties` оригинала (сервер, клиент, редактор), `network.xml`,
  `windowsLayersSet.xml`; графика (`graphicConfig`), картинки, символы, `cockpit.xml`.
* Загрузка DF XML (`a661_df` → `a661_layer` → `a661_widget` → `model`/`arrayprop`/
  `structprop`, расширения сохраняются), обратная запись DF (редактор).
* Каталог виджетов Supplements 2–8 из эталонных определений; проверка значений при загрузке
  и при изменении из протокола; перечислители (`A661_TRUE`, `A661_CENTER`, …).
* Протокол Part 1 4.5.4: блоки, команды, все структуры параметров (включая массивы,
  буферы параметров, `POS_XY`), обе записи байт (big/little-endian), уведомления об ошибках.
* Среда выполнения CDS: установка параметров, запросы слоя, фокус. События от нажатий: кнопки,
  переключатели, чекбоксы, multi-state, слайдеры, edit box, combo box, scroll list.
* Отрисовка в OpenGL 3.3 Core через реентерабельный glad: панели (в т. ч. вкладки, маска,
  трансляция, вращение, взаимоисключающие контейнеры, scroll panel), надписи (шрифты из
  таблицы, поворот), кнопки всех видов, чекбоксы, слайдеры, edit box, combo box, scroll list,
  векторные символы (все `A661_SYMBOL_DEFN_*`), картинки, графические примитивы (линия,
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
  и «Communication log» (отправленное/принятое).
* Редактор «ARINC 661 Editor»: меню File / Edit / View / Runtime / Help с иконками и
  клавишами (Ctrl+N/O/W/S, Ctrl+Z/Y, Del, Ctrl+F, Ctrl+G, Ctrl+0/-/+, F5/F6), панель
  инструментов, причаливаемые панели «Widgets» (дерево с колонками Widget/Type/ID и
  фильтром), «Properties» (группы Identification / Layout / Appearance / Parameters,
  подсказка по выбранному параметру) и «Output» (таблица уровня/времени/источника,
  фильтр по уровню, сохранение в файл), вкладки DF с кнопкой закрытия, окно приветствия
  с последними файлами, строка состояния (координаты курсора в единицах слоя, масштаб).
  На канве: выбор и перетаскивание виджетов (с привязкой к сетке), правая кнопка —
  контекстное меню создания/удаления там, где кликнули, Ctrl+колесо — масштаб вокруг
  курсора, средняя кнопка — прокрутка, стрелки — сдвиг выделенного виджета; Undo/Redo.
  Диалог «New widget» — таблица типов с поиском и фильтром по категории.
* Раскладка панелей (wxAUI, живое изменение размеров, прозрачная подсказка при
  перетаскивании) запоминается между запусками (`~/.config/j661.conf` на Linux, в реестре
  на Windows); View → Reset layout сразу возвращает расположение по умолчанию. Каждая
  панель, включая центральную (вкладки DF редактора, элемент клиента), имеет постоянное
  имя: раскладка, сохранённая предыдущей версией, не прячет панель, которой в ней нет.
  Самопроверка: `J661_SMOKE=layout j661-editor --screenshot x.png` пишет в Output
  «layout restored: … =true» (сохранённая раскладка, запись без центральной панели, сброс).

## Отличия от оригинала и открытые вопросы

* Внешний вид виджетов — нейтральный «кабинный» стиль; таблицы стилей Look and Feel
  оригинала (Swing CSS, synth2, JavaFX CSS) не интерпретируются (список UI читается и выбирается, вид не меняет).
* Не перенесены: Java-плагины (Scenario, Scripting, Debug Tools), редактор Set Background /
  Convert / Align-Distribute / Settings, маски-клиппинги произвольной формы
  (прямоугольные считаются), элементы карт (`A661_MAP*` рисуются как контейнеры), binary DF
  (читается и пишется XML), анимации Supplement 6.
* Отрисовка — C++ (OpenGL), а не Swing/JavaFX; шрифты — системные через wxWidgets.
* Java-специфика оригинала (модули, подключаемые jar, applet) не переносилась.
