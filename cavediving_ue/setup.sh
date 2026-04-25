#!/usr/bin/env bash
# One-time setup: build the project for Mac and create the rpath symlinks
# the resulting binaries assume. After this, `./run.sh` will start the game.
set -euo pipefail

ENGINE="/Users/Shared/Epic Games/UE_5.7"
PROJECT="$(cd "$(dirname "$0")" && pwd)"
UPROJECT="$PROJECT/CaveDiving.uproject"

if [[ ! -d "/Applications/Xcode.app" ]]; then
  echo "ERROR: Xcode.app is required at /Applications/Xcode.app for Mac builds." >&2
  echo "Install Xcode (the full IDE, not just Command Line Tools) and re-run." >&2
  exit 1
fi
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer

echo "==> Generating project files..."
"$ENGINE/Engine/Build/BatchFiles/Mac/GenerateProjectFiles.sh" \
  -project="$UPROJECT" -game -engine

echo "==> Building CaveDivingEditor (Development)..."
"$ENGINE/Engine/Build/BatchFiles/Mac/Build.sh" \
  CaveDivingEditor Mac Development \
  -Project="$UPROJECT" -WaitMutex -FromMsBuild

echo "==> Building CaveDiving game target (Development)..."
"$ENGINE/Engine/Build/BatchFiles/Mac/Build.sh" \
  CaveDiving Mac Development \
  -Project="$UPROJECT" -WaitMutex -FromMsBuild

echo "==> Wiring up rpath symlinks for the standalone binary..."
# The Modern Xcode build mode bakes @executable_path/../UE/Engine and
# @executable_path/../UE/CaveDiving/Binaries/Mac into the binary's RPATHs.
# Without these symlinks the standalone exe fails dyld with
# "Library not loaded: @rpath/libmetalirconverter.dylib".
mkdir -p "$PROJECT/Binaries/UE/CaveDiving/Binaries"
ln -snf "$ENGINE/Engine"          "$PROJECT/Binaries/UE/Engine"
ln -snf "$PROJECT/Binaries/Mac"   "$PROJECT/Binaries/UE/CaveDiving/Binaries/Mac"

echo
echo "==> Done. Run ./run.sh to launch the game."
