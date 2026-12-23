# SPDX-License-Identifier: MIT
"""Before each build: compress data/index.html and put it into the firmware.

One step less to flash, the page always fits the firmware, and a page of 12 KB
instead of 40 KB leaves memory for several browsers at once.
"""
import gzip, os
Import("env")  # noqa: F821  (from PlatformIO)

out = os.path.join(env.subst("$BUILD_DIR"), "generated")  # noqa: F821
source = open(os.path.join(env.subst("$PROJECT_DIR"), "data", "index.html"), encoding="utf-8").read()  # noqa: F821
# Indentation and whole-line comments stay in the source; the page has no text where they matter
lines = (line.strip() for line in source.split("\n"))
page = gzip.compress("\n".join(l for l in lines if l and not l.startswith("//")).encode(), 9, mtime=0)
print(f"Page: {len(page)} bytes compressed")
text = ("// Made by embed_page.py from data/index.html\n#pragma once\n#include <stdint.h>\n"
        "static const uint8_t PAGE_GZ[] = {" + ",".join(map(str, page)) + "};\n")
os.makedirs(out, exist_ok=True)
path = os.path.join(out, "page_gz.h")
if not os.path.exists(path) or open(path).read() != text:
    open(path, "w").write(text)
env.Append(CPPPATH=[out])  # noqa: F821
