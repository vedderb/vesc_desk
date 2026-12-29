#!/usr/bin/env bash
# build.sh [--test]: builds the program in build/, and runs the tests. For Linux, macOS and Windows with Git Bash.
# QT_DIR is where Qt is, for example /opt/Qt/6.12.0/gcc_64. Without it CMake looks for it.
# BUILD_DIR is where to build, and JOBS how many files are compiled at the same time.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

BUILD_DIR="${BUILD_DIR:-build}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"

cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release ${QT_DIR:+"-DCMAKE_PREFIX_PATH=$QT_DIR"} ${CMAKE_OPTIONS:-}
cmake --build "$BUILD_DIR" --config Release --parallel "$JOBS"

if [ "${1:-}" = --test ]; then
    if command -v cygpath >/dev/null && [ -n "${QT_DIR:-}" ]; then
        PATH="$(cygpath "$QT_DIR")/bin:$PATH" # Windows looks for the libraries of Qt there
    fi
    ctest --test-dir "$BUILD_DIR" -C Release --output-on-failure --parallel 5
fi
