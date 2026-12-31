#!/usr/bin/env bash
# package_windows.sh: makes RepoWatch-win64.zip in dist/ of what build.sh made. Runs in Git Bash on Windows.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

QT_DIR="${QT_DIR:?Set QT_DIR to where Qt is}"
APP=build/RepoWatch
rm -rf "$APP" dist/RepoWatch-win64.zip
mkdir -p "$APP" dist
cp "$(find build -name repowatch.exe -not -path '*/RepoWatch/*' | head -1)" "$APP/"
cmake --install build --config Release --component licenses --prefix "$APP"
"$QT_DIR/bin/windeployqt" --release --no-translations --no-system-d3d-compiler --no-opengl-sw --compiler-runtime "$APP/repowatch.exe"
(cd build && cmake -E tar cf ../dist/RepoWatch-win64.zip --format=zip RepoWatch)
"$APP/repowatch.exe" --version
