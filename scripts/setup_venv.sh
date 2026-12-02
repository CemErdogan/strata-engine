#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."

venv=".venv"
requirements="scripts/requirements.txt"
stamp="$venv/.requirements.sha256"
wanted="$(shasum -a 256 "$requirements" | cut -d' ' -f1)"

if [ -x "$venv/bin/python" ] && [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$wanted" ]; then
    exit 0
fi

mkdir -p build/logs
python3 -m venv "$venv"
"$venv/bin/python" -m pip install --quiet --disable-pip-version-check -r "$requirements" >build/logs/setup_venv.log 2>&1 || {
    tail -n 20 build/logs/setup_venv.log >&2
    exit 1
}
printf '%s\n' "$wanted" >"$stamp"
echo "python environment ready in $venv"
