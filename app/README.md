# j661 — инструментарий ARINC 661 на C++23

Порт Java-инструментария ARINC 661 (`~/toolchains/j661fx`) на современный C/C++ стек:
три программы — **сервер** (симулятор кабиной системы отображения, CDS), **клиент**
(тестовое приложение-UA, шлёт команды виджетам) и **редактор** файлов определений (DF) —
с общей библиотекой бизнес-логики, отделённой от интерфейса.

| Слой | Что это | Технологии |
|---|---|---|
| `projects/lib/arinc661-core` | модель (слои, виджеты, символы, картинки, шрифты, палитра), каталог типов виджетов, чтение/запись DF XML, бинарный протокол UA ↔ CDS, рантайм CDS, TOML-конфигурация | pugixml, tomlplusplus, spdlog |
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
config/*.toml                   конфигурации трёх программ
examples/*.xml                  пример DF и файла символов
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
ctest --preset gcc-15                 # модульные тесты (GoogleTest)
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
cpm requires list            # что подключено
cpm add <name> <git-url> <tag>   # новая зависимость в кладовую
cpm requires add <name>      # записать её в deps.toml и перегенерировать Find-модули
cpm generate .               # только перегенерировать
```

Подключены: wxWidgets 3.3.4, Boost 1.91 (Asio), pugixml 1.16, tomlplusplus 3.4, glad 2.0.8,
glm 1.0.2, spdlog 1.17, GTest 1.18. Опции сборки сторонних проектов задаются в
`bootstrap.cmake` (до `find_package`) и продублированы в `deps.toml`.

## Запуск

```sh
out/gcc-15/bin/j661-server --config config/server.toml      # CDS: слушает UA (TCP 5555)
out/gcc-15/bin/j661-client --config config/client.toml      # UA: подключиться, слать команды
out/gcc-15/bin/j661-editor examples/arincWindowClient1.xml  # редактор DF
```

Без `--config` берётся `config/<program>.toml` из рабочей папки или рядом с программой.

Общий параметр **`--screenshot file.png`**: программа стартует как обычно, рисует ~120 кадров,
сохраняет картинку окна в PNG и завершается; окно при этом не забирает фокус (в Windows — ещё и
позади остальных). `--frames N` меняет число кадров.

### Конфигурация сервера (TOML)

```toml
title = "ARINC 661 Server"
palette = ["#000000", "#FFFFFF", ...]   # индексы цветов из DF

[network]
protocol = "tcp"      # tcp | udp
host = "127.0.0.1"
port = 5555           # tcp: порт слушателя; udp: входной порт
outputPort = 5556     # udp: порт для событий
bigEndian = false

[display]
width = 1000          # дисплей в пикселях
height = 1000
background = "#0A0A0C"
refreshRate = 20      # к/с; 0 — перерисовка только по изменению
layersStartVisible = true
layersStartActive = true

[files]
definitions = ["examples/arincWindowClient1.xml"]
symbols = "examples/symbols.xml"
pictures = "examples/pictures.xml"    # необязательно

[[font]]              # шрифт по индексу ARINC 661
index = 0
family = "DejaVu Sans Mono"
size = 14

[[layer]]             # где показывать слой (пиксели); без записей — мозаика по дисплею
id = 1
context = 1
x = 0
y = 0
width = 1000
height = 1000
```

Клиент использует те же `[network]` и `[files]`; редактор — `recentFiles`.

### Протокол

Сообщение: `"A661"` + длина (uint32, big-endian) + версия (uint8) + порядок байт (`'L'`/`'B'`),
далее блоки `commandId (uint32) | blockLength (uint32) | данные` в объявленном порядке байт.
Команды слоя (`A661_CMD_LAYER_VISIBLE/HIDE/ACTIVE/INACTIVE`: layerId, context),
`A661_CMD_WIDGET_PARAMETER` (layerId, context, widgetId, paramId uint16, тип uint8, значение),
отчёты об ошибках (`A661_ERR_LAYER_UNKNOWN`, `A661_ERR_WIDGET_UNKNOWN`,
`A661_ERR_PARAMETER_UNKNOWN`, `A661_ERR_PARAMETER_TYPE_MISMATCH`, `A661_ERR_UNUSED_COMMAND`,
`A661_ERR_INVALID_COMMAND_STRUCTURE`, `A661_ERR_LAYER_NOT_ACTIVE`, `A661_ERR_WRONG_ARINC_ID`),
уведомления `A661_NOTIFY_WIDGET_EVENT` / `A661_NOTIFY_LAYER_EVENT`. Ответы идут в том же
порядке байт, что и запрос. Идентификаторы параметров: общие — `0xA001…` (`Visible` = `0xA001`),
собственные у типа — с `0xB001`; см. `arinc661/core/protocol.h` и каталог в `widget_library.cpp`.

## Cargo-мостик для Craft Anything

Craft Anything умеет автоматически собирать и проверять только Cargo-проекты, поэтому рядом
лежат `Cargo.toml`, `build.rs` и `src/main.rs`: `cargo build` вызывает CMake (gcc-15, если найден)
и собирает `out/default/bin/*`, а исполняемый файл `j661` просто запускает настоящий
`j661-server`, передавая ему все аргументы (включая `--screenshot`). Сам порт — чистый CMake/cpm;
мостик можно удалить без последствий для проекта.

## Что реализовано

* Загрузка DF XML (два варианта раскладки `<model><layer>`), файлов символов и картинок;
  обратная запись DF (редактор).
* Каталог из ~30 типов виджетов ARINC 661 с параметрами, признаками «изменяется в рантайме»
  и «событие»; проверка значений при загрузке и при изменении из протокола.
* Рантайм CDS: видимость/активность слоёв, установка параметров, отчёты об ошибках,
  события от нажатий (кнопки, переключатели, чекбоксы, радио, слайдеры, edit box, combo box).
* Отрисовка в OpenGL 3.3 Core через реентерабельный glad: панели, вкладки, надписи (текст
  растеризуется средствами ОС через wxWidgets), кнопки, чекбоксы, радио, edit box, слайдеры,
  combo box, mutable symbol (векторные символы), картинки, графические примитивы (линия,
  прямоугольник, треугольник, многоугольник, круг, дуга).
* Сервер: дерево слоёв/виджетов, текущие параметры, лог, сетка и рамки виджетов, меню.
* Клиент: выбор слоя/виджета и изменяемого параметра, ввод значения, отправка команд слоёв,
  журнал событий и ошибок CDS.
* Редактор: дерево с контекстным меню (добавить/удалить виджет, добавить слой),
  редактируемая таблица параметров с проверкой, предпросмотр слоя, предпросмотр XML, сохранение.

## Отличия от оригинала и открытые вопросы

* Оригинал не открывался (clean room): интерфейс и поведение восстановлены по стандарту
  ARINC 661 и трём обёрткам запуска (`~/.local/bin/j661-*`). Конфигурация — TOML вместо
  `.properties`; ключи оригинала неизвестны и не читаются.
* Точные идентификаторы команд и параметров протокола, имена параметров экзотических виджетов
  (`TabbedPanelsNumber`, `Vertices`, …) — по памяти о стандарте, без сверки с оригиналом;
  сервер и клиент этого набора согласованы между собой.
* Картинки (`A661_PICTURE`) поддерживаются через wxImage, но примера с файлом картинок нет;
  карты (`A661_MAPHORZ/VERT_*`) отображаются как контейнеры без элементов карты.
* Java-специфика оригинала (Swing/JavaFX, модули, подключаемые плагины) не переносилась.
