#!/bin/sh
# One command from a fresh clone to the VPK and the data folder for the PS Vita, from your own copy of the game:
#   ./build.sh [/path/to/FUEL]        (--check, --no-music, --yes, --send HOST; docs/INSTALL.md)
here="$(cd "$(dirname "$0")" && pwd)"
if ! command -v python3 >/dev/null 2>&1; then
	echo "Python 3 is needed first:" >&2
	echo "  macOS:                  xcode-select --install" >&2
	echo "  Debian, Ubuntu, WSL:    sudo apt install python3 python3-venv build-essential cmake ninja-build curl bzip2 xz-utils git" >&2
	exit 1
fi
exec python3 -B "$here/tools/setup.py" "$@"
