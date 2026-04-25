#!/usr/bin/env bash
# Two-step launcher:
#   1) If /Game/Materials/M_CavernWalls hasn't been built yet, run the editor
#      headlessly with -ExecutePythonScript to import the PNG textures and
#      assemble the M_CavernWalls material asset (one-time, ~30s).
#   2) Launch UnrealEditor in -game mode for the standalone gameplay session.
set -euo pipefail

ENGINE="/Users/Shared/Epic Games/UE_5.7"
PROJ_DIR="$(cd "$(dirname "$0")" && pwd)"
UPROJECT="$PROJ_DIR/CaveDiving.uproject"
EDITOR="$ENGINE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"

MATERIAL_UASSET="$PROJ_DIR/Content/Materials/M_CavernWalls.uasset"
PY_SCRIPT="$PROJ_DIR/Content/Python/bootstrap_cavern_walls.py"

if [[ ! -f "$MATERIAL_UASSET" ]]; then
  echo "==> Bootstrapping cavern-walls textures + material (one-time, ~30s)..."
  # Note: no -nullrhi — Interchange texture import requires a real Slate app.
  # The script calls quit_editor() when it sees -bootstrap-cavewalls in argv.
  "$EDITOR" "$UPROJECT" \
    -run=pythonscript -script="$PY_SCRIPT" -bootstrap-cavewalls \
    -unattended -nopause -log -StdOut -ForceLogFlush \
    || echo "(material build returned non-zero; continuing — fallback material will be used)"
fi

exec "$EDITOR" "$UPROJECT" -game -windowed -resx=1600 -resy=900 \
  -log -StdOut -ForceLogFlush
