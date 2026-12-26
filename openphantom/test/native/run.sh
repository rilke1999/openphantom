#!/bin/sh
# SPDX-License-Identifier: MIT
# Build and run the desktop tests. Needs only a C++ compiler.
set -e
cd "$(dirname "$0")/../.."
out="$(mktemp -d)"; trap 'rm -rf "$out"' EXIT
san="-O2 -g -Wall -Wextra -fsanitize=address,undefined"
for f in lib/simon/src/*.c; do ${CC:-cc} -std=c11 $san -c "$f" -o "$out/$(basename "$f").o" & done; wait
${CXX:-c++} -std=gnu++17 $san -Iinclude -Ilib/simon/src test/native/test_core.cpp "$out"/*.o -o "$out/test_core"
${CXX:-c++} -std=gnu++17 $san -Itest/native/stub -Iinclude -Isrc -Ilib/simon/src test/native/test_archive.cpp src/GameArchive.cpp -o "$out/test_archive"
${CXX:-c++} -std=gnu++17 $san -Itest/native/stub -Iinclude -Isrc -Ilib/simon/src test/native/test_journal.cpp src/GameJournal.cpp "$out"/*.o -o "$out/test_journal"
${CXX:-c++} -std=gnu++17 $san -Iinclude test/native/test_phantom.cpp -o "$out/test_phantom"
"$out/test_archive"
"$out/test_journal"
"$out/test_phantom"
"$out/test_core"
