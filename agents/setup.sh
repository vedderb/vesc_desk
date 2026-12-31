#!/bin/bash
# setup.sh [claude|codex|antigravity|gemini ...]: takes AGENTS.md into use for all projects on this computer, for claude when nothing is given. Each
# agent has another name for that file. What is there already is never overwritten: when it is another one the differences are shown.
set -e
from=$(cd "$(dirname "$0")" && pwd)

addRules() { # The file that the agent reads
    mkdir -p "$(dirname "$1")"
    if [ ! -e "$1" ]; then
        cp "$from/AGENTS.md" "$1"
        echo "Added $1"
    elif cmp -s "$from/AGENTS.md" "$1"; then
        echo "$1 is the same already"
    else
        echo "$1 is another one and was left as it is. Lines with - are only there, and those with + only here:"
        diff -u "$1" "$from/AGENTS.md" || true
    fi
}

addSettings() { # From, to. Other settings stay.
    python3 - "$1" "$2" <<'END'
import json, os, sys

source, target = sys.argv[1], os.path.realpath(sys.argv[2])
with open(source) as file:
    wanted = json.load(file)
settings = {}
if os.path.exists(target):
    with open(target) as file:
        try:
            settings = json.load(file)
        except ValueError as error:
            sys.exit(f"{target} can not be read and was left as it is: {error}")
if all(settings.get(name) == value for name, value in wanted.items()):
    print(target, "has the settings already")
else:
    settings.update(wanted)
    with open(target + ".new", "w") as file:
        json.dump(settings, file, indent=2)
        file.write("\n")
    os.replace(target + ".new", target)
    print("Set", ", ".join(wanted), "in", target)
END
}

for agent in "${@:-claude}"; do
    case $agent in
        claude)
            folder=${CLAUDE_CONFIG_DIR:-$HOME/.claude}
            addRules "$folder/CLAUDE.md"
            addSettings "$from/claude/settings.json" "$folder/settings.json" ;;
        codex) addRules "${CODEX_HOME:-$HOME/.codex}/AGENTS.md" ;;
        antigravity | gemini) addRules "$HOME/.gemini/GEMINI.md" ;; # Both read this one
        *) echo "$agent is not known: claude, codex, antigravity or gemini" >&2; exit 1 ;;
    esac
done
