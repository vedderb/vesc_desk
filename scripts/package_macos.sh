#!/usr/bin/env bash
# package_macos.sh: makes RepoWatch-macos.dmg in dist/ of what build.sh made.
# It is not signed by a developer that Apple knows, so macOS asks before it is opened.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

QT_DIR="${QT_DIR:?Set QT_DIR to where Qt is}"
rm -rf build/package
mkdir -p build/package dist
cp -R build/repowatch.app build/package/RepoWatch.app
cmake --install build --component licenses --prefix build/package/RepoWatch.app/Contents/Resources
"$QT_DIR/bin/macdeployqt" build/package/RepoWatch.app -codesign=-
ln -s /Applications build/package/Applications
hdiutil create -volname RepoWatch -srcfolder build/package -format UDZO -ov dist/RepoWatch-macos.dmg
build/package/RepoWatch.app/Contents/MacOS/repowatch --version
