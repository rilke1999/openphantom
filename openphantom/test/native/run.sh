#!/bin/sh
# SPDX-License-Identifier: MIT
# Build and run the desktop tests. Needs only a C++ compiler.
set -e
cd "$(dirname "$0")/../.."
out="$(mktemp -d)"; trap 'rm -rf "$out"' EXIT
${CXX:-c++} -std=gnu++17 -O2 -Wall -Wextra -fsanitize=address,undefined -Iinclude \
    test/native/test_core.cpp src/engine_dummy.cpp -o "$out/test_core"
"$out/test_core"
