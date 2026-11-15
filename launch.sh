#!/usr/bin/env bash
# Launches FPSGame in a window (uncooked, through the editor binary). Run from Git Bash:
#   ./launch.sh            one game, 1600x900
#   ./launch.sh 2          two games side by side (e.g. to test Host on LAN / Join)
#   ./launch.sh 1 1280 720 one game at 1280x720
# Engine location: set UE_ROOT to override the default below.
set -euo pipefail

UE_ROOT="${UE_ROOT:-D:/C disk/Unreal Engine/UE_5.8}"
GAME_EXE="$UE_ROOT/Engine/Binaries/Win64/UnrealEditor.exe"

COUNT="${1:-1}"
WIDTH="${2:-}"
HEIGHT="${3:-}"

# Project file as a Windows path (pwd -W works in Git Bash / MSYS).
PROJECT_DIR="$(cd "$(dirname "$0")" && (pwd -W 2>/dev/null || pwd))"
PROJECT="$PROJECT_DIR/FPSGame.uproject"

if [[ ! -f "$GAME_EXE" ]]; then
	echo "Unreal Engine not found at: $GAME_EXE" >&2
	echo "Set UE_ROOT to your UE 5.8 folder, e.g.  UE_ROOT='C:/Program Files/Epic Games/UE_5.8' ./launch.sh" >&2
	exit 1
fi
if ! [[ "$COUNT" =~ ^[1-9][0-9]*$ ]]; then
	echo "Usage: ./launch.sh [count] [width] [height]" >&2
	exit 1
fi

# One game: 1600x900. Several: half-width windows next to each other.
if [[ -z "$WIDTH" ]]; then
	if (( COUNT == 1 )); then WIDTH=1600; HEIGHT=900; else WIDTH=960; HEIGHT=540; fi
fi
HEIGHT="${HEIGHT:-$(( WIDTH * 9 / 16 ))}"

for (( i = 0; i < COUNT; i++ )); do
	X=$(( (i % 2) * WIDTH ))
	Y=$(( 40 + (i / 2) * (HEIGHT + 40) ))
	echo "Starting game $(( i + 1 ))/$COUNT at ${WIDTH}x${HEIGHT} (+${X}+${Y})"
	# No map argument: the game opens on the main menu map (Config/DefaultEngine.ini GameDefaultMap).
	"$GAME_EXE" "$PROJECT" -game -windowed -ResX="$WIDTH" -ResY="$HEIGHT" -WinX="$X" -WinY="$Y" -log >/dev/null 2>&1 &
	disown
	# Give each instance a head start; starting them at the same instant makes loading slower on low RAM.
	(( i + 1 < COUNT )) && sleep 5
done
echo "Launched. The menu appears after the engine starts (about 20-30 s)."
