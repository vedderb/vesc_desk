#!/usr/bin/env bash
# docker_linux.sh: builds, tests and packages for Linux in a container with Ubuntu 22.04, as the automatic builds do. Use it
# when your own system is newer, as the package only runs on systems that are as new as the one it is built on. The first
# time it downloads Ubuntu, the compiler and Qt.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

docker build -t repowatch-build scripts
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e JOBS -e BUILD_DIR=build-docker -e QT_DIR=/opt/Qt/6.12.0/gcc_64 \
    -v "$PWD:/src" repowatch-build bash -c '/src/scripts/build.sh --test && /src/scripts/package_linux.sh'
