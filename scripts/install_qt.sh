#!/usr/bin/env bash
# install_qt.sh <folder>: downloads Qt to the folder with aqtinstall and prints where it is, for QT_DIR. For the automatic
# builds and the container. It needs git and Python with venv, and not an account at Qt.
set -euo pipefail

VERSION=6.12.0
AQT=4c759852b1108cc801d8e24979136b895b5155d4 # After 3.3.0, which does not find Qt 6.12 for Windows
case "$(uname -s)" in
    Linux) HOST=linux; ARCH=linux_gcc_64; FOLDER=gcc_64 ;;
    Darwin) HOST=mac; ARCH=clang_64; FOLDER=macos ;;
    *) HOST=windows; ARCH=win64_msvc2022_64; FOLDER=msvc2022_64 ;;
esac

if [ ! -d "$1/$VERSION/$FOLDER/bin" ]; then
    TOOLS=$(mktemp -d)
    trap 'rm -rf "$TOOLS"' EXIT
    "$(command -v python || command -v python3)" -m venv "$TOOLS/venv" >&2
    BIN="$TOOLS/venv/bin"
    [ -d "$BIN" ] || BIN="$TOOLS/venv/Scripts" # Windows
    "$BIN/python" -m pip install --quiet "git+https://github.com/miurahr/aqtinstall@$AQT" >&2
    # qtimageformats is for pictures in WebP. The one for PDF has the version of Chromium in the middle.
    (cd "$TOOLS" && "$BIN/python" -m aqt install-qt $HOST desktop $VERSION $ARCH -m qtimageformats qtpdf@6.140.0 -O "$1") >&2
fi
echo "$1/$VERSION/$FOLDER"
