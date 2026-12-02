#!/usr/bin/env bash
set -u
root="$(cd "$(dirname "$0")/.." && pwd)"
python="$root/.venv/bin/python"

if [ ! -x "$python" ]; then
    echo "SKIPPED: $root/.venv does not exist; run scripts/setup_venv.sh to enable this test"
    exit 77
fi
exec "$python" "$@"
