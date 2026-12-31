#!/usr/bin/env bash
# package_linux.sh: makes vesc_desk-x86_64.AppImage in dist/ of what build.sh made. It runs on distributions that are at
# least as new as the one it is built on, see docker_linux.sh.
# APPIMAGETOOL and APPIMAGE_RUNTIME can be files that are here already. Otherwise they are downloaded once, to tools in the build folder.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

QT_DIR="${QT_DIR:?Set QT_DIR to where Qt is, for example /opt/Qt/6.12.0/gcc_64}"
BUILD_DIR="${BUILD_DIR:-build}"
APP="$BUILD_DIR/appdir"
TOOLS="$BUILD_DIR/tools"

fetch() { # <file> <address> <sha256>
    if [ ! -f "$TOOLS/$1" ]; then
        mkdir -p "$TOOLS"
        curl -fsSL --retry 3 -o "$TOOLS/$1.part" "$2"
        echo "$3  $TOOLS/$1.part" | sha256sum --check --quiet
        mv "$TOOLS/$1.part" "$TOOLS/$1"
    fi
}
if [ -z "${APPIMAGETOOL:-}" ]; then
    fetch appimagetool https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage \
          ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
    APPIMAGETOOL="$TOOLS/appimagetool"
fi
if [ -z "${APPIMAGE_RUNTIME:-}" ]; then
    fetch runtime https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
          2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
    APPIMAGE_RUNTIME="$TOOLS/runtime"
fi

rm -rf "$APP"
DESTDIR="$PWD/$APP" cmake --install "$BUILD_DIR" --prefix /usr --strip
cp res/vesc_desk.desktop res/vesc_desk.png "$APP/"
ln -s usr/bin/vesc_desk "$APP/AppRun"

# Only the plugins that are used
for plugin in platforms/libqxcb.so platforms/libqwayland.so platforms/libqoffscreen.so platformthemes/libqgtk3.so \
              platformthemes/libqxdgdesktopportal.so wayland-shell-integration/libxdg-shell.so \
              wayland-decoration-client/libbradient.so xcbglintegrations/libqxcb-glx-integration.so \
              imageformats/libq{gif,ico,jpeg,svg,webp}.so iconengines/libqsvgicon.so \
              tls/libqopensslbackend.so; do # It uses the OpenSSL of the system
    [ -f "$QT_DIR/plugins/$plugin" ] || { echo "$plugin is not in this Qt"; exit 1; }
    install -D "$QT_DIR/plugins/$plugin" "$APP/usr/plugins/$plugin"
done
printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$APP/usr/bin/qt.conf"

# The libraries from Qt that these need, and those for X11 that not every distribution has
mkdir -p "$APP/usr/lib"
find "$APP/usr/bin" "$APP/usr/plugins" -type f ! -name qt.conf -print0 \
    | LD_LIBRARY_PATH="$QT_DIR/lib" xargs -0 ldd | awk -v qt="$QT_DIR/lib/" 'index($3, qt) == 1 {print $3}' | sort -u \
    | while read -r lib; do cp -L "$lib" "$APP/usr/lib/"; done
for lib in libxcb-cursor.so.0 libxcb-icccm.so.4 libxcb-image.so.0 libxcb-keysyms.so.1 libxcb-render-util.so.0 \
           libxcb-shape.so.0 libxcb-util.so.1 libxcb-xkb.so.1 libxkbcommon.so.0 libxkbcommon-x11.so.0; do
    path=$(ldconfig -p | awk -v lib=$lib '$1 == lib && /x86-64/ && !path {path = $NF} END {print path}')
    [ -n "$path" ] || { echo "$lib is not installed"; exit 1; }
    cp -L "$path" "$APP/usr/lib/"
done
mkdir -p dist
chmod +x "$APPIMAGETOOL"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" --no-appstream --runtime-file "$APPIMAGE_RUNTIME" "$APP" \
    dist/new.AppImage
APPIMAGE_EXTRACT_AND_RUN=1 dist/new.AppImage --version
mv dist/new.AppImage dist/vesc_desk-x86_64.AppImage # The old one can be running, which goes on when its file is replaced
