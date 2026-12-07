#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if command -v python3 >/dev/null 2>&1; then
    PY=python3
elif command -v python >/dev/null 2>&1; then
    PY=python
else
    echo "[ERROR] Python 3 is required (python3 not found in PATH)." >&2
    exit 1
fi

if [ "$#" -eq 0 ] || [ "$1" = "--gui" ]; then
    exec "$PY" "$ROOT/scripts/jar2pocketgo_gui.py"
fi

if [ "$1" = "setup" ]; then
    shift
    exec "$PY" "$ROOT/scripts/setup_sdk.py" "$@"
fi

if [ "$1" = "doctor" ]; then
    exec "$PY" "$ROOT/scripts/setup_sdk.py" --check
fi

exec "$PY" "$ROOT/scripts/build_game.py" "$@"
