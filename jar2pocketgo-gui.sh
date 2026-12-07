#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if command -v python3 >/dev/null 2>&1; then
    exec python3 "$ROOT/scripts/jar2pocketgo_gui.py" "$@"
elif command -v python >/dev/null 2>&1; then
    exec python "$ROOT/scripts/jar2pocketgo_gui.py" "$@"
else
    echo "[ERROR] Python 3 is required (python3 not found in PATH)." >&2
    exit 1
fi
