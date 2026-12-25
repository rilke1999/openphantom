#!/bin/sh
# SPDX-License-Identifier: MIT
# release/make.sh VERSION "WHAT IS NEW": builds the firmware with motors and puts it here, for the workbench to install.
set -e
cd "$(dirname "$0")/.."
v=$1; what=$2; [ -n "$what" ] || { sed -n 3p "$0"; exit 2; }
grep -q "OPENPHANTOM_VERSION=.\"$v" platformio.ini || { echo "platformio.ini names another version"; exit 1; }
# Without the names of folders on this computer
PLATFORMIO_BUILD_FLAGS="-DOPENPHANTOM_SAFE_MODE=0 -fmacro-prefix-map=$HOME=~" ${PIO:-pio} run
b=${PLATFORMIO_BUILD_DIR:-.pio/build}/phantom
strings "$b/firmware.bin" | grep "$HOME" && { echo "the program contains paths of this computer"; exit 1; }
mkdir -p "release/$v"; cp "$b/firmware.bin" "$b/partitions.bin" "release/$v/"
python3 - "$v" "$what" <<'PY'
import datetime, hashlib, json, pathlib, sys
v, what = sys.argv[1:]; d = pathlib.Path("release"); m = d / "manifest.json"
old = json.loads(m.read_text())["releases"] if m.exists() else []
def f(name, at): b = (d / v / name).read_bytes(); return {"path": f"{v}/{name}", "at": at, "size": len(b), "sha256": hashlib.sha256(b).hexdigest()}
new = {"version": v, "date": str(datetime.date.today()), "what": what, "files": [f("partitions.bin", 0x8000), f("firmware.bin", 0x10000)]}
m.write_text(json.dumps({"releases": [new] + [r for r in old if r["version"] != v]}, indent=1) + "\n")
print(json.dumps(new, indent=1))
PY
