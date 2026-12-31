#!/usr/bin/env bash
# package_windows.sh: makes vesc_desk-win64.zip in dist/ of what build.sh made. Runs in Git Bash on Windows.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

QT_DIR="${QT_DIR:?Set QT_DIR to where Qt is}"
APP=build/vesc_desk
rm -rf "$APP" dist/vesc_desk-win64.zip
mkdir -p "$APP" dist
cp "$(find build -name vesc_desk.exe -not -path '*/vesc_desk/*' | head -1)" "$APP/"
cmake --install build --config Release --component licenses --prefix "$APP"
"$QT_DIR/bin/windeployqt" --release --no-translations --no-system-d3d-compiler --no-opengl-sw --compiler-runtime "$APP/vesc_desk.exe"
(cd build && cmake -E tar cf ../dist/vesc_desk-win64.zip --format=zip vesc_desk)
"$APP/vesc_desk.exe" --version
