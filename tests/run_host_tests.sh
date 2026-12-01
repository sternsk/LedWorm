#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
test_binary=$(mktemp /tmp/ledworm-tests.XXXXXX)
layout_test_binary=$(mktemp /tmp/ledworm-layout-tests.XXXXXX)
trap 'rm -f "$test_binary" "$layout_test_binary"' EXIT
"${CXX:-g++}" -std=c++17 -Wall -Wextra -Werror -pthread -DLEDWORM_HOST_TEST \
    -fsanitize=address,undefined -fno-omit-frame-pointer -g \
    -Itests/host_stubs -Isrc tests/multiplayer_test.cpp \
    src/ledworm.cpp src/player_manager.cpp src/matrix_renderer.cpp \
    -o "$test_binary"
"$test_binary"
"${CXX:-g++}" -std=c++17 -Wall -Wextra -Werror -DMATRIX_LAYOUT_21X16 \
    -DMATRIX_ROTATION=0 \
    -Itests/host_stubs -Isrc tests/matrix_layout_test.cpp src/matrix_renderer.cpp \
    -o "$layout_test_binary"
"$layout_test_binary"
