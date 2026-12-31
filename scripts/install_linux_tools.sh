#!/usr/bin/env bash
# install_linux_tools.sh: what is needed to build and package on Ubuntu 22.04, besides Qt. Run as root.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends \
    ca-certificates curl git build-essential file desktop-file-utils python3 python3-pip python3-venv \
    libgl1-mesa-dev libegl1 libfontconfig1 libfreetype6 libdbus-1-3 libglib2.0-0 libwayland-client0 libwayland-cursor0 \
    libx11-xcb1 libxkbcommon0 libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-util1 libxcb-xkb1
python3 -m pip install --quiet cmake==3.31.6 # Qt 6.12 needs 3.25, and Ubuntu 22.04 has 3.22
