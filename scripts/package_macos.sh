#!/usr/bin/env bash
# package_macos.sh: makes vesc_desk-macos.dmg in dist/ of what build.sh made.
# It is not signed by a developer that Apple knows, so macOS asks before it is opened.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

QT_DIR="${QT_DIR:?Set QT_DIR to where Qt is}"
rm -rf build/package
mkdir -p build/package dist
cp -R build/vesc_desk.app "build/package/VESC Desk.app"
cmake --install build --component licenses --prefix "build/package/VESC Desk.app/Contents/Resources"
"$QT_DIR/bin/macdeployqt" "build/package/VESC Desk.app" -codesign=-
ln -s /Applications build/package/Applications
hdiutil create -volname "VESC Desk" -srcfolder build/package -format UDZO -ov dist/vesc_desk-macos.dmg
"build/package/VESC Desk.app/Contents/MacOS/vesc_desk" --version
