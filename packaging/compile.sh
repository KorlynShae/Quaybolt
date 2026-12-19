#!/usr/bin/env bash
set -euo pipefail
export LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen
cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=ON
cmake --build /build --parallel "${JOBS:-6}"
ctest --test-dir /build --output-on-failure -j 3
