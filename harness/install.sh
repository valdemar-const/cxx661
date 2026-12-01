#!/bin/sh
# Установка харнесса проверки русского текста (dev-harness) в проект.
#
#   sh harness/install.sh
#   HARNESS=/path/to/dev-harness sh harness/install.sh
#
# Харнесс (github: valdemar-const/dev-harness) — личный репозиторий автора.
# Скрипт копирует .agents/, .githooks/, justfile в корень проекта, добавляет
# термины проекта в словарь, скрывает харнесс от git через .git/info/exclude,
# создаёт .venv и включает хуки. Повторный запуск безопасен.

set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
HARNESS=${HARNESS:-$HOME/workspace/personal/dev-harness}
SKILL=.agents/skills/simplified-technical-russian
LEXICON=$SKILL/scripts/spell_ru_allowlist.txt

cd "$ROOT"

if [ ! -d "$HARNESS/.githooks" ]; then
    echo "Харнесс не найден: $HARNESS" >&2
    echo "Задайте путь: HARNESS=/path/to/dev-harness sh harness/install.sh" >&2
    exit 1
fi

mkdir -p "$SKILL"
cp -r "$HARNESS/.agents/skills/simplified-technical-russian/." "$SKILL/"
mkdir -p .githooks
cp "$HARNESS"/.githooks/* .githooks/
cp "$HARNESS/justfile" justfile

# Термины проекта: по одному слову в строку, без повторов.
touch "$LEXICON"
while IFS= read -r word; do
    [ -n "$word" ] || continue
    case "$word" in \#*) continue ;; esac
    if ! grep -qix -- "$word" "$LEXICON"; then
        echo "$word" >> "$LEXICON"
    fi
done < harness/spell_ru_allowlist.txt

# Скрыть харнесс и локальные файлы от индекса (не трогая .gitignore).
EXCLUDE=.git/info/exclude
touch "$EXCLUDE"
add_exclude() {
    if ! grep -qxF -- "$1" "$EXCLUDE"; then
        echo "$1" >> "$EXCLUDE"
    fi
}
add_exclude "/.agents/"
add_exclude "/.githooks/"
add_exclude "/justfile"
add_exclude "/.venv/"
add_exclude "__pycache__/"
add_exclude "*.pyc"
add_exclude "/glossary.json"
add_exclude "/pinned/"
add_exclude "/opencode.json"

# Окружение проверок.
if [ ! -x .venv/bin/python ]; then
    python3 -m venv .venv
fi
.venv/bin/python -m pip install --upgrade -q pip
.venv/bin/python -m pip install -q -r "$SKILL/scripts/requirements.txt"

# Хуки.
git config core.hooksPath .githooks

echo "Готово: хуки включены (core.hooksPath=.githooks), словарь проекта дополнен."
echo "Проверка: .venv/bin/python $SKILL/scripts/spell_ru.py app/README.md"
