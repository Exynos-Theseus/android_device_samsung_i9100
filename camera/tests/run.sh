#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Builds and runs the camera core unit tests on the host (Linux headers
# needed; on the Mac run it inside the theseus-build container):
#   camera/tests/run.sh [build dir]
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-${TMPDIR:-/tmp}/theseus-camera-tests}
mkdir -p "$out"
CXX=${CXX:-c++}
flags="-std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer"
$CXX $flags -I"$here/core/include" -I"$here/tests" \
    "$here"/core/autofocus.cpp "$here"/core/config.cpp "$here"/core/media.cpp "$here"/core/capture.cpp "$here"/core/jpeg.cpp "$here"/core/still.cpp \
    "$here"/core/camera.cpp "$here"/core/io.cpp "$here"/tests/test_core.cpp \
    -o "$out/test_core"
"$out/test_core" "$here/config/theseus_camera.conf"
